/**
 * @file Pcg.c
 * @brief pcg: deterministic ids, chunks that join without doubles, edits that change only the
 * instances they affect, overrides that survive an evaluation, and the productions Scatter,
 * Cluster, Choice, Place and When on the plane. When.materials and the productions bound to a
 * material run on the GPU, which the Placement tests of test/gpu/render cover.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "texture.h"
#include "terrain.h"

/** Order two ids.
 *
 * @param a The first id
 * @param b The second id
 * @return Their order
 */
static int pcg_id_cmp(
    const void *a,
    const void *b)
{
    uint64_t ia = *(const uint64_t*)a, ib = *(const uint64_t*)b;

    return (ia > ib) - (ia < ib);
}

void Pcg_same_seed_same_ids(void) {
    ecs_world_t *worlds[3];
    uint64_t *ids[3];
    int32_t counts[3] = {0}, w, i;
    for (w = 0; w < 3; w ++) {
        ecs_world_t *world = worlds[w] = ecs_init();
        ECS_IMPORT(world, Box);
        if (w == 1) {
            for (i = 0; i < 100; i ++) {
                ecs_new(world);
            }
        }

        char *path = box_app_locate("test/assets/world/pcg.flecs");
        test_assert(path != NULL);
        test_assert(ecs_script_run_file(world, path) == 0);
        ecs_os_free(path);
        ecs_entity_t area = ecs_new(world);
        ecs_set(world, area, Position, {0, 0, 0});
        ecs_set(world, area, Rectangle, {{100, 100}});
        ecs_set(world, area, PcgArea, {
            .rule = ecs_lookup(world, "Grove"), .seed = w == 2 ? 2 : 1,
            .chunk = w == 1 ? 16 : 64 });
        ecs_progress(world, 0);

        const PcgStatus *s = ecs_get(world, area, PcgStatus);
        test_assert(s != NULL);
        test_bool(s->invalid, false);
        test_int(s->pending, 0);
        test_assert(s->instances > 0);
        ids[w] = ecs_os_malloc_n(uint64_t, s->instances);
        ecs_iter_t it = ecs_children(world, area);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                uint64_t id = box_pcg_instance_id(world, it.entities[i]);
                if (id) {
                    test_assert(counts[w] < s->instances);
                    test_assert(box_pcg_instance(world, area, id) == it.entities[i]);
                    ids[w][counts[w] ++] = id;
                }
            }
        }

        test_int(counts[w], s->instances);
        qsort(ids[w], (size_t)counts[w], sizeof(uint64_t), pcg_id_cmp);
    }

    test_int(counts[0], counts[1]);
    for (i = 0; i < counts[0]; i ++) {
        test_assert(ids[0][i] == ids[1][i]);
        test_assert(i == 0 || ids[0][i] != ids[0][i - 1]);
    }

    int32_t shared = 0, j = 0;
    for (i = 0; i < counts[0]; i ++) {
        while (j < counts[2] && ids[2][j] < ids[0][i]) {
            j ++;
        }

        shared += j < counts[2] && ids[2][j] == ids[0][i];
    }

    test_assert(shared < counts[0] / 4);
    for (w = 0; w < 3; w ++) {
        ecs_os_free(ids[w]);
        ecs_fini(worlds[w]);
    }
}

void Pcg_same_ids_by_name(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t a = ecs_new(world), b = ecs_new(world);
    ecs_set(world, a, Position, {0, 0, 0});
    ecs_set(world, a, Rectangle, {{60, 60}});
    ecs_set(world, a, PcgArea, { .rule = ecs_lookup(world, "Forest"), .seed = 3 });
    ecs_set(world, b, Position, {0, 0, 0});
    ecs_set(world, b, Rectangle, {{60, 60}});
    ecs_set(world, b, PcgArea, { .rule = ecs_lookup(world, "Forest"), .seed = 3 });
    ecs_progress(world, 0);

    int32_t i, n = 0;
    ecs_iter_t it = ecs_children(world, a);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            uint64_t id = box_pcg_instance_id(world, it.entities[i]);
            if (!id) {
                continue;
            }

            ecs_entity_t other = box_pcg_instance(world, b, id);
            test_assert(other != 0);
            test_assert(other != it.entities[i]);
            test_str(ecs_get_name(world, other), ecs_get_name(world, it.entities[i]));
            const Position *p = ecs_get(world, it.entities[i], Position);
            const Position *q = ecs_get(world, other, Position);
            test_flt(p->x, q->x);
            test_flt(p->z, q->z);
            test_assert(ecs_has_id(world, it.entities[i], PcgPlaced));
            test_assert(ecs_has_pair(world, it.entities[i], EcsIsA,
                ecs_lookup(world, "PcgTree")));
            n ++;
        }
    }

    test_int(n, ecs_get(world, b, PcgStatus)->instances);
    test_assert(n > 20);
    ecs_fini(world);
}

void Pcg_neighbors_join_without_doubles(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t whole = ecs_new(world), tiled = ecs_new(world);
    ecs_set(world, whole, Position, {200, 0, 200});
    ecs_set(world, whole, Rectangle, {{120, 120}});
    ecs_set(world, whole, PcgArea, {
        .rule = ecs_lookup(world, "Grove"), .seed = 9, .chunk = 1000 });
    ecs_set(world, tiled, Position, {200, 0, 200});
    ecs_set(world, tiled, Rectangle, {{120, 120}});
    ecs_set(world, tiled, PcgArea, {
        .rule = ecs_lookup(world, "Grove"), .seed = 9, .chunk = 10 });
    ecs_progress(world, 0);

    const PcgStatus *ws = ecs_get(world, whole, PcgStatus);
    const PcgStatus *ts = ecs_get(world, tiled, PcgStatus);
    test_int(ws->chunks, 1);
    test_assert(ts->chunks >= 144);
    test_int(ts->pending, 0);
    test_assert(ws->instances > 50);
    test_int(ts->instances, ws->instances);

    int32_t i, n = 0;
    ecs_iter_t it = ecs_children(world, whole);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            uint64_t id = box_pcg_instance_id(world, it.entities[i]);
            if (!id) {
                continue;
            }

            ecs_entity_t other = box_pcg_instance(world, tiled, id);
            test_assert(other != 0);
            const Position *p = ecs_get(world, it.entities[i], Position);
            const Position *q = ecs_get(world, other, Position);
            test_flt(p->x, q->x);
            test_flt(p->z, q->z);
            test_assert(ecs_get_target(world, other, EcsIsA, 0) ==
                ecs_get_target(world, it.entities[i], EcsIsA, 0));
            n ++;
        }
    }

    test_int(n, ws->instances);
    ecs_fini(world);
}

void Pcg_grid_cells_join_without_doubles(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t whole = ecs_new(world), grid = ecs_new(world);
    ecs_set(world, whole, Position, {0, 0, 0});
    ecs_set(world, whole, Rectangle, {{200, 200}});
    ecs_set(world, whole, PcgArea, { .rule = ecs_lookup(world, "Grove"), .seed = 4 });
    ecs_set(world, grid, Position, {0, 0, 0});
    ecs_set(world, grid, PcgArea, { .rule = ecs_lookup(world, "Grove"), .seed = 4 });
    ecs_set(world, grid, ChunkGrid, { .cell_size = {20, 0, 20}, .levels = {30} });
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {5, 0, 5});
    ecs_add(world, focus, WorldFocus);
    for (int32_t f = 0; f < 4; f ++) {
        ecs_progress(world, 0);
    }

    const PcgStatus *gs = ecs_get(world, grid, PcgStatus);
    test_bool(gs->invalid, false);
    test_int(gs->pending, 0);
    test_assert(gs->chunks > 4);
    test_assert(gs->instances > 0);

    int32_t i, n = 0, inside = 0;
    ecs_iter_t it = ecs_children(world, whole);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            uint64_t id = box_pcg_instance_id(world, it.entities[i]);
            if (!id) {
                continue;
            }

            const Position *p = ecs_get(world, it.entities[i], Position);
            int32_t cell[3] = {
                (int32_t)floor(p->x / 20.0f), 0, (int32_t)floor(p->z / 20.0f) };
            ecs_entity_t other = box_pcg_instance(world, grid, id);
            if (box_chunk_grid_cell(world, grid, cell, NULL)) {
                test_assert(other != 0);
                const Position *q = ecs_get(world, other, Position);
                test_flt(p->x, q->x);
                test_flt(p->z, q->z);
                inside ++;
            } else {
                test_assert(other == 0);
            }
        }
    }

    it = ecs_children(world, grid);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            n += box_pcg_instance_id(world, it.entities[i]) != 0;
        }
    }

    test_int(n, gs->instances);
    test_assert(inside <= n);
    test_assert(inside > 0);
    ecs_fini(world);
}

void Pcg_edit_changes_only_affected(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t bush = ecs_lookup(world, "PcgBush");
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{80, 80}});
    ecs_set(world, area, PcgArea, { .rule = ecs_lookup(world, "Grove"), .seed = 6 });
    ecs_progress(world, 0);

    ecs_entity_t tree = ecs_lookup(world, "PcgTree");
    int32_t count = ecs_get(world, area, PcgStatus)->instances, i, n = 0;
    ecs_entity_t *before = ecs_os_malloc_n(ecs_entity_t, count);
    ecs_entity_t *prefab = ecs_os_malloc_n(ecs_entity_t, count);
    Position *pos = ecs_os_malloc_n(Position, count);
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            if (box_pcg_instance_id(world, it.entities[i])) {
                before[n] = it.entities[i];
                prefab[n] = ecs_get_target(world, it.entities[i], EcsIsA, 0);
                pos[n ++] = *ecs_get(world, it.entities[i], Position);
            }
        }
    }

    test_int(n, count);

    ecs_entity_t center = ecs_lookup(world, "GroveSet.center");
    test_assert(center != 0);
    PcgChoice *choice = ecs_ensure(world, center, PcgChoice);
    choice->options[0].emit = tree;
    ecs_modified(world, center, PcgChoice);
    ecs_progress(world, 0);

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_int(s->instances, count);
    int32_t kept = 0, replaced = 0;
    for (i = 0; i < count; i ++) {
        if (prefab[i] == bush || prefab[i] == tree) {
            test_assert(ecs_is_alive(world, before[i]));
            test_assert(ecs_has_pair(world, before[i], EcsIsA, prefab[i]));
            const Position *p = ecs_get(world, before[i], Position);
            test_flt(p->x, pos[i].x);
            test_flt(p->z, pos[i].z);
            kept ++;
        } else {
            test_assert(!ecs_is_alive(world, before[i]));
            replaced ++;
        }
    }

    test_assert(kept > 0);
    test_assert(replaced > 0);
    test_int(s->created, replaced);
    test_int(s->deleted, replaced);
    ecs_os_free(before);
    ecs_os_free(prefab);
    ecs_os_free(pos);
    ecs_fini(world);
}

void Pcg_resize_keeps_inner_instances(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{100, 100}});
    ecs_set(world, area, PcgArea, {
        .rule = ecs_lookup(world, "Forest"), .seed = 2, .chunk = 25 });
    ecs_progress(world, 0);

    int32_t count = ecs_get(world, area, PcgStatus)->instances, i, n = 0;
    ecs_entity_t *before = ecs_os_malloc_n(ecs_entity_t, count);
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            if (box_pcg_instance_id(world, it.entities[i])) {
                before[n ++] = it.entities[i];
            }
        }
    }

    ecs_set(world, area, Rectangle, {{50, 50}});
    ecs_progress(world, 0);

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_assert(s->instances < count);
    test_int(s->created, 0);
    int32_t alive = 0;
    for (i = 0; i < n; i ++) {
        if (ecs_is_alive(world, before[i])) {
            const Position *p = ecs_get(world, before[i], Position);
            test_assert(fabs(p->x) <= 25 && fabs(p->z) <= 25);
            alive ++;
        }
    }

    test_int(alive, s->instances);
    ecs_os_free(before);
    ecs_fini(world);
}

void Pcg_overrides_survive(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ECS_TAG(world, Marked);
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{60, 60}});
    ecs_set(world, area, PcgArea, { .rule = ecs_lookup(world, "Grove"), .seed = 8 });
    ecs_progress(world, 0);

    ecs_entity_t bush = ecs_lookup(world, "PcgBush"), marked = 0;
    int32_t i;
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            if (!marked && ecs_has_pair(world, it.entities[i], EcsIsA, bush)) {
                marked = it.entities[i];
            }
        }
    }

    test_assert(marked != 0);
    ecs_add(world, marked, Marked);
    ecs_set(world, marked, Rgb, {1, 2, 3});
    ecs_entity_t child = ecs_entity(world, { .parent = marked, .name = "note" });
    Scale before = *ecs_get(world, marked, Scale);

    ecs_entity_t place = ecs_lookup(world, "GroveBush.bush");
    PcgPlace *pl = ecs_ensure(world, place, PcgPlace);
    pl->scale.min = 2;
    pl->scale.max = 3;
    ecs_modified(world, place, PcgPlace);
    ecs_progress(world, 0);

    test_assert(ecs_is_alive(world, marked));
    test_assert(ecs_has(world, marked, Marked));
    test_assert(ecs_has(world, marked, Rgb));
    test_int(ecs_get(world, marked, Rgb)->r, 1);
    test_assert(ecs_is_alive(world, child));
    test_assert(ecs_get_parent(world, child) == marked);
    const Scale *after = ecs_get(world, marked, Scale);
    test_assert(after->x >= 2 && after->x <= 3);
    test_assert(after->x != before.x);
    test_int(ecs_get(world, area, PcgStatus)->created, 0);

    ecs_set(world, area, PcgArea, { .rule = ecs_lookup(world, "Grove"), .seed = 8, .chunk = 20 });
    ecs_progress(world, 0);
    test_assert(ecs_is_alive(world, marked));
    test_assert(ecs_has(world, marked, Marked));
    ecs_fini(world);
}

void Pcg_script_declared_instance_kept(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t probe = ecs_new(world);
    ecs_set(world, probe, Position, {0, 0, 0});
    ecs_set(world, probe, Rectangle, {{40, 40}});
    ecs_set(world, probe, PcgArea, { .rule = ecs_lookup(world, "Forest"), .seed = 1 });
    ecs_progress(world, 0);

    char name[32] = {0};
    int32_t i;
    ecs_iter_t it = ecs_children(world, probe);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count && !name[0]; i ++) {
            if (box_pcg_instance_id(world, it.entities[i])) {
                ecs_os_strcpy(name, ecs_get_name(world, it.entities[i]));
            }
        }
    }

    test_assert(name[0] != 0);
    char *code = flecs_asprintf(
        "using box.transform\nusing box.world\nusing box.terrain\nusing box.material\n"
        "woods {\n  Position: {0, 0, 0}\n  Rectangle: {size: {40, 40}}\n"
        "  pcg.Area: {rule: Forest, seed: 1}\n  %s { Rgb: {4, 0, 0} }\n}\n", name);
    ecs_entity_t script = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "woods_script" }), .code = code });
    test_assert(script != 0);
    ecs_os_free(code);
    ecs_progress(world, 0);

    ecs_entity_t woods = ecs_lookup(world, "woods");
    test_assert(woods != 0);
    ecs_entity_t inst = ecs_lookup_child(world, woods, name);
    test_assert(inst != 0);
    test_assert(box_pcg_instance(world, woods, box_pcg_instance_id(world, inst)) == inst);
    test_assert(ecs_has_pair(world, inst, EcsIsA, ecs_lookup(world, "PcgTree")));
    test_assert(ecs_has_id(world, inst, PcgPlaced));
    test_int(ecs_get(world, inst, Rgb)->r, 4);
    test_int(ecs_get(world, woods, PcgStatus)->instances,
        ecs_get(world, probe, PcgStatus)->instances);

    PcgArea *a = ecs_ensure(world, woods, PcgArea);
    a->rule = ecs_lookup(world, "Grove");
    ecs_modified(world, woods, PcgArea);
    ecs_progress(world, 0);
    test_assert(ecs_is_alive(world, inst));
    test_assert(!ecs_has_pair(world, inst, EcsIsA, ecs_lookup(world, "PcgTree")));
    test_assert(!ecs_has_id(world, inst, PcgPlaced));
    test_int(ecs_get(world, inst, Rgb)->r, 4);
    ecs_fini(world);
}

void Pcg_cluster_and_choice(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t tree = ecs_lookup(world, "PcgTree"), rock = ecs_lookup(world, "PcgRock");
    ecs_entity_t bush = ecs_lookup(world, "PcgBush");
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{200, 200}});
    ecs_set(world, area, PcgArea, { .rule = ecs_lookup(world, "Grove"), .seed = 11 });
    ecs_progress(world, 0);

    int32_t trees = 0, rocks = 0, bushes = 0, i;
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            if (!box_pcg_instance_id(world, e)) {
                continue;
            }

            const Scale *s = ecs_get(world, e, Scale);
            const Position *p = ecs_get(world, e, Position);
            test_assert(fabs(p->x) <= 100 && fabs(p->z) <= 100);
            if (ecs_has_pair(world, e, EcsIsA, bush)) {
                test_assert(s->x >= 0.5f && s->x <= 1.5f);
                bushes ++;
            } else if (ecs_has_pair(world, e, EcsIsA, tree)) {
                test_flt(s->x, 1);
                trees ++;
            } else {
                test_assert(ecs_has_pair(world, e, EcsIsA, rock));
                rocks ++;
            }
        }
    }

    int32_t points = trees + rocks;
    test_assert(points > 100);
    test_assert(trees > 2 * rocks);
    test_assert(rocks > 0);
    test_assert(bushes >= 2 * points * 9 / 10);
    test_assert(bushes <= 4 * points);
    ecs_fini(world);
}

void Pcg_when_filters(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t trees = ecs_lookup(world, "Forest.trees");
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{100, 100}});
    ecs_set(world, area, PcgArea, { .rule = ecs_lookup(world, "Forest"), .seed = 1 });
    ecs_progress(world, 0);
    int32_t all = ecs_get(world, area, PcgStatus)->instances;
    test_assert(all > 50);

    ecs_set(world, trees, PcgWhen, { .height = {1, 4}, .material_min = 0.5f, .field = -1,
        .chance = 1 });
    ecs_progress(world, 0);
    test_int(ecs_get(world, area, PcgStatus)->instances, 0);

    ecs_set(world, trees, PcgWhen, { .height = {-1, 1}, .material_min = 0.5f, .field = -1,
        .chance = 0.5f });
    ecs_progress(world, 0);
    int32_t half = ecs_get(world, area, PcgStatus)->instances;
    test_assert(half > all / 4 && half < all * 3 / 4);

    ecs_set(world, trees, PcgWhen, { .edge = {.min = 10, .max = -1}, .material_min = 0.5f,
        .field = -1, .chance = 1 });
    ecs_progress(world, 0);
    int32_t i, inner = 0;
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            if (box_pcg_instance_id(world, it.entities[i])) {
                const Position *p = ecs_get(world, it.entities[i], Position);
                test_assert(fabs(p->x) <= 40.01 && fabs(p->z) <= 40.01);
                inner ++;
            }
        }
    }

    test_int(inner, ecs_get(world, area, PcgStatus)->instances);
    test_assert(inner > 0 && inner < all);

    ecs_remove(world, trees, PcgWhen);
    ecs_progress(world, 0);
    test_int(ecs_get(world, area, PcgStatus)->instances, all);
    ecs_fini(world);
}

void Pcg_remove_area_deletes_instances(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{50, 50}});
    ecs_set(world, area, PcgArea, { .rule = ecs_lookup(world, "Forest"), .seed = 1 });
    ecs_progress(world, 0);
    test_assert(ecs_get(world, area, PcgStatus)->instances > 0);
    test_assert(ecs_count_id(world, PcgPlaced) > 0);

    ecs_remove(world, area, PcgArea);
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, PcgPlaced), 0);

    ecs_set(world, area, PcgArea, { .rule = ecs_lookup(world, "Forest"), .seed = 1 });
    ecs_progress(world, 0);
    test_assert(ecs_count_id(world, PcgPlaced) > 0);
    ecs_delete(world, area);
    test_int(ecs_count_id(world, PcgPlaced), 0);
    ecs_fini(world);
}

static void network_headless(ecs_world_t *world) {
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
}

void Pcg_network_sample(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    network_headless(world);
    char *path = box_app_locate("etc/scenes/pcg-medieval/brookvale.flecs");
    test_assert(path != NULL);
    ecs_entity_t script = ecs_script(world, {.filename = path});
    ecs_os_free(path);
    test_assert(script != 0);
    ecs_progress(world, 0.016f);

    ecs_entity_t e = ecs_lookup(world, "village");
    test_assert(e != 0);
    const PcgMatches *matches = ecs_get(world, e, PcgMatches);
    test_assert(matches != NULL);
    path = box_app_locate("test/assets/world/pcg-medieval.txt");
    test_assert(path != NULL);
    FILE *fixture = fopen(path, "r");
    ecs_os_free(path);
    test_assert(fixture != NULL);
    int count = ecs_vec_count(&matches->items);
    bool *seen = ecs_os_calloc_n(bool, count);
    char name[64];
    int id, expected = 0;
    float x, y, z;
    while (fscanf(fixture, "%63s %d %f %f %f", name, &id, &x, &y, &z) == 5) {
        bool found = false;
        for (int j = 0; j < count; j ++) {
            const PcgMatch *hit = ecs_vec_get_t(&matches->items, PcgMatch, j);
            if (seen[j] || hit->owner != id || !hit->signal ||
                strcmp(ecs_get_name(world, hit->signal), name))
            {
                continue;
            }

            if (fabsf(hit->position[0] - x) < 0.0005f &&
                fabsf(hit->position[1] - y) < 0.0005f &&
                fabsf(hit->position[2] - z) < 0.0005f)
            {
                seen[j] = found = true;
                break;
            }
        }

        test_assert(found);
        expected ++;
    }

    test_int(expected, 150);
    test_int(count, expected);
    ecs_os_free(seen);
    fclose(fixture);
    ecs_fini(world);
}

void Pcg_network_edit(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_set(world, ecs_new(world), MeshShader, {
        .architectural = true, .vertex_data = true, .double_sided = true
    });
    ecs_entity_t actions = ecs_new(world);
    ecs_entity_t tools[5];
    PcgEdit commands[] = {EditNext, EditWidth, EditUndo, EditRedo, EditReset};
    for (int i = 0; i < 5; i ++) {
        tools[i] = ecs_new_w_pair(world, EcsChildOf, actions);
        ecs_set(world, tools[i], Action, {0});
        ecs_set(world, tools[i], PcgTool, {.op = commands[i], .delta = 2});
    }

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, PcgEditor, {.actions = actions});
    PcgNetwork *net = ecs_ensure(world, e, PcgNetwork);
    *ecs_vec_append_t(NULL, &net->sites, PcgSite) = (PcgSite){
        .id = 13, .kind = Gable, .width = 4, .height = 3, .depth = 3, .pitch = 1.6f
    };
    ecs_modified(world, e, PcgNetwork);
    ecs_progress(world, 0.016f);
    int widths[] = {4, 6, 4, 6, 4};
    for (int i = 0; i < 5; i ++) {
        box_input_action_press(world, tools[i], 1);
        ecs_progress(world, 0.016f);
        ecs_progress(world, 0.016f);
        const PcgNetwork *current = ecs_get(world, e, PcgNetwork);
        const PcgSite *site = ecs_vec_first(&current->sites);
        test_int(site->width, widths[i]);
        ecs_entity_t shape = ecs_lookup_child(world, e, "structures");
        test_assert(shape != 0);
        const Mesh3 *mesh = ecs_get(world, shape, Mesh3);
        test_assert(mesh != NULL);
        test_assert(ecs_vec_count(&mesh->vertices) > 0);
    }

    ecs_fini(world);
}

void Pcg_network_spatial_batches(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_set(world, ecs_new(world), MeshShader, {
        .architectural = true, .vertex_data = true, .double_sided = true
    });
    ecs_entity_t e = ecs_new(world);
    PcgNetwork *net = ecs_ensure(world, e, PcgNetwork);
    for (int i = 0; i < 3; i ++) {
        *ecs_vec_append_t(NULL, &net->sites, PcgSite) = (PcgSite){
            .id = i + 1, .kind = Gable, .x = i == 0 ? 0 : i == 1 ? -480 : 480,
            .width = 4, .height = 3, .depth = 3, .pitch = 1.6f
        };
    }
    ecs_modified(world, e, PcgNetwork);
    ecs_progress(world, 0.016f);

    ecs_entity_t root = ecs_lookup_child(world, e, "structures");
    const Mesh3 *center = ecs_get(world, root, Mesh3);
    test_assert(center != NULL);
    const vec3 *points = ecs_vec_first(&center->vertices);
    for (int i = 0; i < ecs_vec_count(&center->vertices); i ++) {
        test_assert(fabsf(points[i][0]) < 4);
    }
    ecs_entity_t cells[2] = {0};
    ecs_iter_t it = ecs_children(world, root);
    while (ecs_children_next(&it)) {
        for (int i = 0; i < it.count; i ++) {
            const Mesh3 *mesh = ecs_get(world, it.entities[i], Mesh3);
            test_assert(mesh != NULL);
            test_assert(ecs_vec_count(&mesh->vertices) > 0);
            points = ecs_vec_first(&mesh->vertices);
            int side = points[0][0] > 0;
            test_assert(!cells[side]);
            cells[side] = it.entities[i];
            for (int j = 0; j < ecs_vec_count(&mesh->vertices); j ++) {
                test_assert(fabsf(points[j][0] - (side ? 480 : -480)) < 4);
            }
        }
    }
    test_assert(cells[0] && cells[1]);
    net = ecs_get_mut(world, e, PcgNetwork);
    ecs_vec_set_count_t(NULL, &net->sites, PcgSite, 1);
    ecs_modified(world, e, PcgNetwork);
    ecs_progress(world, 0.016f);
    test_assert(!ecs_is_alive(world, cells[0]));
    test_assert(!ecs_is_alive(world, cells[1]));
    test_assert(ecs_has(world, root, Mesh3));
    ecs_fini(world);
}

void Pcg_network_city_blocks(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    network_headless(world);
    char *path = box_app_locate("etc/scenes/pcg-medieval/marches.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script(world, {.filename = path}) != 0);
    ecs_os_free(path);
    ecs_progress(world, 0.016f);

    int blocks[3] = {0}, buildings[3] = {0};
    int64_t triangles[3] = {0};
    ecs_iter_t it = ecs_each(world, PcgNetwork);
    while (ecs_each_next(&it)) {
        const PcgNetwork *net = ecs_field(&it, PcgNetwork, 0);
        for (int i = 0; i < it.count; i ++) {
            ecs_entity_t base = ecs_lookup_child(world, it.entities[i], "structures");
            const Mesh3 *mesh = ecs_get(world, base, Mesh3);
            test_assert(mesh != NULL);
            int level = !net[i].flat_trim ? 0 : net[i].rule ? 1 : 2;
            int count = ecs_count_id(world, ecs_pair(EcsIsA, base));
            blocks[level] += count;
            triangles[level] += (int64_t)count * ecs_vec_count(&mesh->indices) / 3;
            const PcgSite *sites = ecs_vec_first(&net[i].sites);
            for (int j = 0; j < ecs_vec_count(&net[i].sites); j ++) {
                if (sites[j].kind == Gable || sites[j].kind == Hip) {
                    buildings[level] += count;
                }
            }
        }
    }
    for (int i = 0; i < 3; i ++) {
        test_int(blocks[i], 1024);
        test_int(buildings[i], 12288);
        test_assert(triangles[i] > 0);
    }
    test_assert(triangles[0] > triangles[1]);
    test_assert(triangles[1] > triangles[2]);
    ecs_fini(world);
}

void Pcg_network_draw(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    network_headless(world);
    char *path = box_app_locate("etc/scenes/pcg-medieval/brookvale.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script(world, {.filename = path}) != 0);
    ecs_os_free(path);
    ecs_progress(world, 0.016f);
    ecs_progress(world, 0.016f);
    ecs_entity_t e = ecs_lookup(world, "village");
    const PcgNetwork *v = ecs_get(world, e, PcgNetwork);
    int n = ecs_vec_count(&v->sites);
    box_input_action_press(world, ecs_lookup(world, "tools.path"), 1);
    ecs_progress(world, 0.016f);
    ecs_progress(world, 0.016f);
    box_input_mouse_drag(world, &(box_input_sweep_t){
        .from = {0.45f, 0.54f}, .to = {0.55f, 0.6f}, .steps = 5, .normalized = true
    });
    for (int i = 0; i < 9; i ++) {
        ecs_progress(world, 0.016f);
    }

    v = ecs_get(world, e, PcgNetwork);
    test_int(ecs_vec_count(&v->sites), n + 1);
    const PcgSite *path_site = ecs_vec_get_t(&v->sites, PcgSite, n);
    test_int(path_site->kind, Strip);
    test_assert(path_site->count > 2);
    box_input_action_press(world, ecs_lookup(world, "tools.clear"), 1);
    ecs_progress(world, 0.016f);
    test_int(ecs_vec_count(&ecs_get(world, e, PcgNetwork)->sites), 0);
    test_int(ecs_vec_count(&ecs_get(world, e, PcgMatches)->items), 0);
    test_assert(!ecs_has(world, ecs_lookup(world, "river"), Mesh3));
    box_input_action_press(world, ecs_lookup(world, "tools.reset"), 1);
    ecs_progress(world, 0.016f);
    test_int(ecs_vec_count(&ecs_get(world, e, PcgNetwork)->sites), n);
    test_int(ecs_vec_count(&ecs_get(world, e, PcgMatches)->items), 150);
    test_assert(ecs_has(world, ecs_lookup(world, "river"), Mesh3));
    ecs_fini(world);
}

static void network_ticks(ecs_world_t *world, int n) {
    for (int i = 0; i < n; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }
}

void Pcg_network_city_camera(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    network_headless(world);
    char *path = box_app_locate("etc/scenes/pcg-medieval/marches.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script(world, {.filename = path}) != 0);
    ecs_os_free(path);
    network_ticks(world, 3);
    ecs_entity_t camera = ecs_lookup(world, "camera");
    test_assert(ecs_get(world, camera, Camera)->ortho);
    test_assert(ecs_has(world, camera, CameraController));
    test_int(ecs_count(world, CameraController), 1);
    Position air = *ecs_get(world, camera, Position);

    box_input_key_press(world, KeyNum1, 1);
    network_ticks(world, 4);
    test_assert(!ecs_get(world, camera, Camera)->ortho);
    test_assert(ecs_has(world, camera, FirstPersonController));
    test_assert(!ecs_has(world, camera, CameraController));
    box_input_key_press(world, KeyW, 5);
    network_ticks(world, 8);
    Position street = *ecs_get(world, camera, Position);
    test_assert(street.z < 13);
    test_assert(fabs(street.y - 1.7) < 0.1);

    box_input_key_press(world, KeyNum2, 1);
    network_ticks(world, 4);
    test_assert(!ecs_get(world, camera, Camera)->ortho);
    test_assert(!ecs_has(world, camera, FirstPersonController));
    test_assert(ecs_has(world, camera, CameraController));
    test_flt(ecs_get(world, camera, Position)->y, air.y);

    box_input_key_press(world, KeyNum3, 1);
    network_ticks(world, 4);
    test_assert(ecs_get(world, camera, Camera)->ortho);
    test_flt(ecs_get(world, camera, Camera)->ortho_height, 38);
    box_input_key_press(world, KeyNum1, 1);
    network_ticks(world, 4);
    test_flt(ecs_get(world, camera, Position)->z, street.z);
    ecs_fini(world);
}

static void network_click(ecs_world_t *world, float x, float y) {
    box_input_mouse_click(world, KeyMouseLeft, (vec2){x, y}, false, 1);
    network_ticks(world, 4);
}

static ecs_entity_t network_workbench(ecs_world_t *world) {
    network_headless(world);
    char *path = box_app_locate("etc/scenes/pcg-medieval/full-scene.flecs");
    test_assert(path != NULL);
    ecs_entity_t script = ecs_script(world, {.filename = path});
    ecs_os_free(path);
    test_assert(script != 0);
    ecs_entity_t e = ecs_lookup(world, "village");
    PcgEditor *editor = ecs_get_mut(world, e, PcgEditor);
    editor->span = 24;
    editor->yaw = 0;
    editor->tilt = 0.523598776f;
    editor->target[1] = 0;
    ecs_modified(world, e, PcgEditor);
    PcgNetwork *net = ecs_get_mut(world, e, PcgNetwork);
    ecs_vec_clear(&net->sites);
    *ecs_vec_append_t(NULL, &net->sites, PcgSite) = (PcgSite){
        .id = 1, .kind = Barrier, .width = .44f, .height = 3, .count = 4,
        .knots = {{-8, 0}, {-2, 0}, {3, 0}, {8, 0}}
    };
    *ecs_vec_append_t(NULL, &net->sites, PcgSite) = (PcgSite){
        .id = 2, .kind = Gable, .x = -4, .z = -5, .depth = 4,
        .width = 6, .height = 5, .pitch = 2
    };
    ecs_modified(world, e, PcgNetwork);
    network_ticks(world, 5);
    return e;
}

void Pcg_network_wall_pick(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    network_click(world, 600, 430);
    test_int(ecs_get(world, e, PcgSelection)->site.id, 1);
    ecs_entity_t view = ecs_lookup(world, "view");
    const ViewOutline *outline = ecs_get(world, view, ViewOutline);
    test_assert(outline != NULL);
    test_int(ecs_vec_count(&outline->entities), 1);
    network_click(world, 600, 369);
    network_click(world, 600, 369);
    const PcgSelection *sel = ecs_get(world, e, PcgSelection);
    test_int(sel->site.count, 5);
    test_int(sel->point, 1);
    test_assert(fabsf(sel->site.knots[1].x + 5) < 0.05f);
    box_input_mouse_drag(world, &(box_input_sweep_t){
        .from = {480, 369}, .to = {1120, 369}, .steps = 5
    });
    network_ticks(world, 9);
    sel = ecs_get(world, e, PcgSelection);
    test_assert(sel->site.closed);
    test_int(sel->site.count, 4);
    box_input_action_press(world, ecs_lookup(world, "tools.undo"), 1);
    network_ticks(world, 3);
    sel = ecs_get(world, e, PcgSelection);
    test_assert(!sel->site.closed);
    test_int(sel->site.count, 5);
    ecs_fini(world);
}

void Pcg_network_controls(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    network_click(world, 600, 300);
    test_int(ecs_get(world, e, PcgSelection)->site.id, 2);
    box_input_action_press(world, ecs_lookup(world, "tools.scale"), 1);
    network_ticks(world, 3);
    test_int(ecs_get(world, e, PcgSelection)->transform, EditScale);
    box_input_mouse_drag(world, &(box_input_sweep_t){
        .from = {716, 293}, .to = {754, 293}, .steps = 5
    });
    network_ticks(world, 9);
    const PcgSelection *sel = ecs_get(world, e, PcgSelection);
    test_assert(fabsf(sel->site.width - 8.4f) < .1f);
    test_int(sel->site.depth, 4);
    box_input_action_press(world, ecs_lookup(world, "tools.undo"), 1);
    network_ticks(world, 3);
    test_int(ecs_get(world, e, PcgSelection)->site.width, 6);
    box_input_action_press(world, ecs_lookup(world, "tools.turn"), 1);
    network_ticks(world, 3);
    box_input_mouse_drag(world, &(box_input_sweep_t){
        .from = {705, 293}, .to = {640, 358}, .steps = 5
    });
    network_ticks(world, 9);
    test_assert(fabsf(ecs_get(world, e, PcgSelection)->site.rotation - 90) < 1);
    box_input_action_press(world, ecs_lookup(world, "tools.move"), 1);
    network_ticks(world, 3);
    box_input_mouse_drag(world, &(box_input_sweep_t){
        .from = {710, 293}, .to = {750, 293}, .steps = 5
    });
    network_ticks(world, 9);
    test_assert(fabsf(ecs_get(world, e, PcgSelection)->site.x + 3) < .1f);
    ecs_fini(world);
}

void Pcg_network_inspector(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    network_click(world, 600, 430);
    box_input_mouse_drag(world, &(box_input_sweep_t){
        .from = {1360, 366}, .to = {1430, 366}, .steps = 7
    });
    network_ticks(world, 12);
    const PcgSelection *sel = ecs_get(world, e, PcgSelection);
    test_int(sel->site.id, 1);
    test_assert(fabsf(sel->site.width - .85f) < .02f);
    box_input_action_press(world, ecs_lookup(world, "tools.undo"), 1);
    network_ticks(world, 4);
    test_assert(fabsf(ecs_get(world, e, PcgSelection)->site.width - .44f) < .01f);
    network_click(world, 1420, 267);
    network_click(world, 1420, 310);
    test_int(ecs_get(world, e, PcgSelection)->point, 1);
    network_click(world, 42, 107);
    test_uint(ecs_get(world, e, PcgSelection)->tool, ecs_lookup(world, "tools.house"));
    network_click(world, 850, 640);
    test_int(ecs_get(world, e, PcgSelection)->site.kind, Gable);
    ecs_fini(world);
}

void Pcg_network_profile_insert(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    PcgNetwork *net = ecs_get_mut(world, e, PcgNetwork);
    PcgSite *wall = ecs_vec_first(&net->sites);
    for (int i = 0; i < 4; i ++) {
        wall->knots[i].height = i + 1;
    }
    ecs_modified(world, e, PcgNetwork);
    network_ticks(world, 3);
    network_click(world, 600, 450);
    network_click(world, 600, 425);
    network_click(world, 600, 425);
    const PcgSelection *sel = ecs_get(world, e, PcgSelection);
    test_int(sel->site.count, 5);
    test_int(sel->point, 1);
    test_assert(sel->overridden);
    test_assert(fabsf(sel->point_height - 1.36f) < .02f);
    test_int(sel->min_height, 1);
    test_int(sel->max_height, 4);
    ecs_fini(world);
}

void Pcg_network_tool_preview(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    network_click(world, 42, 107);
    box_input_mouse_move(world, 850, 640, false);
    network_ticks(world, 5);
    ecs_entity_t preview = ecs_lookup(world, "village.preview");
    test_assert(preview != 0);
    test_assert(ecs_has(world, preview, Mesh3));
    test_int(box_input_cursor_get(world), CursorCrosshair);
    const PcgNetwork *net = ecs_get(world, e, PcgNetwork);
    test_int(ecs_vec_count(&net->sites), 2);
    network_click(world, 850, 640);
    test_assert(!ecs_has(world, preview, Mesh3));
    net = ecs_get(world, e, PcgNetwork);
    test_int(ecs_vec_count(&net->sites), 3);
    box_input_mouse_move(world, 910, 620, false);
    network_ticks(world, 3);
    test_assert(ecs_has(world, preview, Mesh3));
    box_input_key_press(world, KeyEscape, 1);
    network_ticks(world, 3);
    test_assert(!ecs_has(world, preview, Mesh3));
    test_int(box_input_cursor_get(world), CursorDefault);
    ecs_fini(world);
}

void Pcg_network_delete_keys(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    Key keys[] = {KeyBackspace, KeyDelete};
    for (int i = 0; i < 2; i ++) {
        network_click(world, 600, 430);
        box_input_key_press(world, keys[i], 1);
        network_ticks(world, 4);
        test_int(ecs_vec_count(&ecs_get(world, e, PcgNetwork)->sites), 1);
        test_int(ecs_get(world, e, PcgSelection)->site.id, 0);
        box_input_action_press(world, ecs_lookup(world, "tools.undo"), 1);
        network_ticks(world, 3);
        test_int(ecs_vec_count(&ecs_get(world, e, PcgNetwork)->sites), 2);
    }
    ecs_fini(world);
}

void Pcg_network_surface_placement(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    PcgNetwork *net = ecs_get_mut(world, e, PcgNetwork);
    for (int i = 0; i < 2; i ++) {
        *ecs_vec_append_t(NULL, &net->sites, PcgSite) = (PcgSite){
            .id = 3 + i, .kind = i ? Mount : Climb, .x = -4, .z = -5,
            .payload = ecs_lookup(world, i ? "slotPole" : "slotBlossom")
        };
    }
    ecs_modified(world, e, PcgNetwork);
    network_ticks(world, 4);
    const PcgSockets *sockets = ecs_get(world, e, PcgSockets);
    for (int i = 0; i < ecs_vec_count(&sockets->points); i ++) {
        const PcgSocket *q = ecs_vec_get_t(&sockets->points, PcgSocket, i);
        test_assert(q->owner != 3 && q->owner != 4);
    }
    box_input_action_press(world, ecs_lookup(world, "tools.lantern"), 1);
    box_input_mouse_move(world, 600, 340, false);
    network_ticks(world, 5);
    sockets = ecs_get(world, ecs_lookup(world, "village.preview"), PcgSockets);
    test_int(ecs_vec_count(&sockets->points), 1);
    const PcgSocket *q = ecs_vec_first(&sockets->points);
    test_uint(q->kind, ecs_lookup(world, "slotLamp"));
    test_assert(q->position[2] > -3);
    ecs_fini(world);
}

void Pcg_network_terrain_path(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    PcgNetwork *net = ecs_get_mut(world, e, PcgNetwork);
    ecs_vec_clear(&net->sites);
    *ecs_vec_append_t(NULL, &net->sites, PcgSite) = (PcgSite){
        .id = 1, .kind = Strip, .width = 1.5f, .count = 3,
        .payload = ecs_lookup(world, "pathBiome"),
        .knots = {{-4, 0}, {0, 0}, {0, 5}}
    };
    ecs_modified(world, e, PcgNetwork);
    network_ticks(world, 5);
    test_assert(ecs_count(world, TerrainArea) > 0);
    test_assert(!ecs_has(world, ecs_lookup(world, "village.routes"), Mesh3));
    network_click(world, 800, 480);
    test_int(ecs_get(world, e, PcgSelection)->site.id, 1);
    ecs_fini(world);
}

void Pcg_network_tower_eaves(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    for (int round = 0; round < 2; round ++) {
        for (int gallery = 0; gallery < 2; gallery ++) {
            PcgNetwork *net = ecs_get_mut(world, e, PcgNetwork);
            ecs_vec_clear(&net->sites);
            *ecs_vec_append_t(NULL, &net->sites, PcgSite) = (PcgSite){
                .id = 1, .kind = Hip, .width = 3.3f, .height = 5.14f, .pitch = 3.2f,
                .round = round, .gallery = gallery
            };
            ecs_modified(world, e, PcgNetwork);
            network_ticks(world, 3);
            const Mesh3 *mesh = ecs_get(world, ecs_lookup(world, "village.structures"), Mesh3);
            test_assert(mesh != NULL);
            const vec3 *vertices = ecs_vec_first(&mesh->vertices);
            const vec4 *colors = ecs_vec_first(&mesh->data0);
            float radius = 0;
            for (int i = 0; i < ecs_vec_count(&mesh->vertices); i ++) {
                if (colors[i][3] != 8) {
                    continue;
                }
                const float *v = vertices[i];
                float r = round ? hypotf(v[0], v[2]) : fmaxf(fabsf(v[0]), fabsf(v[2]));
                radius = fmaxf(radius, r);
                test_assert(v[1] >= 5.139f);
            }
            test_assert(radius > 1);
            test_assert(gallery ? radius > 1.65f : radius < 1.45f);
        }
    }
    ecs_fini(world);
}

void Pcg_network_orbit_direction(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    network_workbench(world);
    ecs_entity_t camera = ecs_lookup(world, "camera");
    box_input_mouse_move(world, 800, 400, false);
    network_ticks(world, 3);
    double y = ecs_get(world, camera, Position)->y;
    box_input_mouse_drag(world, &(box_input_sweep_t){
        .from = {800, 400}, .to = {800, 460}, .steps = 5, .button = KeyMouseRight
    });
    network_ticks(world, 9);
    test_assert(ecs_get(world, camera, Position)->y > y);
    box_input_mouse_drag(world, &(box_input_sweep_t){
        .from = {800, 460}, .to = {800, 400}, .steps = 5, .button = KeyMouseRight
    });
    network_ticks(world, 9);
    test_assert(fabs(ecs_get(world, camera, Position)->y - y) < .001);
    ecs_fini(world);
}

void Pcg_network_masonry(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    PcgNetwork *net = ecs_get_mut(world, e, PcgNetwork);
    ecs_vec_clear(&net->sites);
    *ecs_vec_append_t(NULL, &net->sites, PcgSite) = (PcgSite){
        .id = 1, .kind = Barrier, .width = .44f, .height = 2.48f,
        .count = 2, .knots = {{-5, 0}, {5, 0}}
    };
    *ecs_vec_append_t(NULL, &net->sites, PcgSite) = (PcgSite){
        .id = 2, .kind = Strip, .width = 1.26f, .count = 2,
        .knots = {{0, -3}, {0, 3}}, .payload = ecs_lookup(world, "pathBiome")
    };
    ecs_modified(world, e, PcgNetwork);
    network_ticks(world, 4);
    ecs_entity_t routes = ecs_lookup(world, "village.routes");
    const Mesh3 *mesh = ecs_get(world, routes, Mesh3);
    test_assert(mesh != NULL);
    const vec3 *points = ecs_vec_first(&mesh->vertices);
    bool key = false, foot = false;
    for (int i = 0; i < ecs_vec_count(&mesh->vertices); i ++) {
        const float *v = points[i];
        float x = fabsf(v[0]), z = fabsf(v[2]);
        test_assert(x > .5f || v[1] > 1.18f);
        key |= x < .25f && v[1] > 2 && z > .39f;
        foot |= x < 1 && v[1] < .16f && z > .39f;
    }
    test_assert(key && foot);
    net = ecs_get_mut(world, e, PcgNetwork);
    ecs_vec_set_count_t(NULL, &net->sites, PcgSite, 1);
    PcgSite *wall = ecs_vec_first(&net->sites);
    wall->height = .85f;
    ecs_modified(world, e, PcgNetwork);
    network_ticks(world, 4);
    mesh = ecs_get(world, routes, Mesh3);
    points = ecs_vec_first(&mesh->vertices);
    float low = 1.1f, high = 0;
    for (int i = 0; i < ecs_vec_count(&mesh->vertices); i ++) {
        if (points[i][1] > .89f) {
            low = fminf(low, points[i][1]);
            high = fmaxf(high, points[i][1]);
        }
    }
    test_assert(high - low > .05f);
    ecs_fini(world);
}

void Pcg_network_gable_eaves(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    ecs_entity_t finish = ecs_new(world);
    ecs_set(world, finish, PcgFinish, {
        .wall = {0, 200, 0}, .trim = {0, 200, 0}, .roof = {200, 0, 0}
    });
    PcgNetwork *net = ecs_get_mut(world, e, PcgNetwork);
    ecs_vec_clear(&net->sites);
    *ecs_vec_append_t(NULL, &net->sites, PcgSite) = (PcgSite){
        .id = 3, .kind = Gable, .width = 4, .depth = 4, .height = 3,
        .sag = .24f, .pitch = 3, .finish = finish, .masonry = true
    };
    ecs_modified(world, e, PcgNetwork);
    network_ticks(world, 4);
    const Mesh3 *mesh = ecs_get(world, ecs_lookup(world, "village.structures"), Mesh3);
    test_assert(mesh != NULL);
    const vec3 *positions = ecs_vec_first(&mesh->vertices);
    const vec4 *colors = ecs_vec_first(&mesh->data0);
    bool center = false, stone = false;
    for (int i = 0; i < ecs_vec_count(&mesh->vertices); i ++) {
        const float *v = positions[i];
        float x = fabsf(v[0]), z = fabsf(v[2]);
        if (colors[i][1] < .4f || colors[i][0] > .01f || z < 1.999f) {
            continue;
        }
        float drop = .24f * fmaxf(0, 1 - x * x / 4);
        test_assert(v[1] <= 3 - drop - 1.5f * (z - 2) + .002f);
        center |= x < .001f && fabsf(v[1] - 2.76f) < .001f;
        stone |= z > 2.05f && v[1] > 2;
    }
    test_assert(center && stone);
    ecs_fini(world);
}

void Pcg_network_daylight(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    ecs_entity_t sun = ecs_lookup(world, "sun");
    test_assert(ecs_has(world, sun, TimeOfDay));
    float initial = ecs_get(world, sun, Rotation)->x;
    network_click(world, 43, 820);
    float noon = ecs_get(world, sun, TimeOfDay)->hour;
    test_assert(fabsf(noon - 12) < 1);
    test_assert(ecs_get(world, sun, Rotation)->x > initial);
    box_input_mouse_drag(world, &(box_input_sweep_t){
        .from = {43, 820}, .to = {43, 760}, .steps = 6
    });
    network_ticks(world, 10);
    test_assert(ecs_get(world, sun, TimeOfDay)->hour > 20);
    test_assert(ecs_get(world, sun, TimeOfDayStatus)->daylight < .1f);
    test_int(ecs_get(world, e, PcgSelection)->site.id, 0);
    ecs_fini(world);
}

void Pcg_network_reference_editor(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    network_headless(world);
    char *path = box_app_locate("etc/scenes/pcg-medieval/harvest-square.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script(world, {.filename = path}) != 0);
    ecs_os_free(path);
    network_ticks(world, 5);
    ecs_entity_t e = ecs_lookup(world, "village");
    test_assert(!ecs_has_id(world, ecs_lookup(world, "hud.view"), EcsDisabled));
    test_assert(!ecs_lookup(world, "hud.screen.inspector"));
    box_input_action_press(world, ecs_lookup(world, "tools.next"), 1);
    network_ticks(world, 4);
    test_assert(ecs_get(world, e, PcgSelection)->site.id != 0);
    ecs_entity_t panel = ecs_lookup(world, "hud.screen.inspector");
    test_assert(panel != 0);
    test_assert(ecs_has(world, panel, LayoutBounds));
    test_assert(ecs_get(world, panel, LayoutBounds)->height < 900);
    box_input_key_press(world, KeyEscape, 1);
    network_ticks(world, 4);
    test_assert(!ecs_lookup(world, "hud.screen.inspector"));
    ecs_fini(world);
}

void Pcg_network_point_delete(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    network_click(world, 600, 430);
    network_click(world, 720, 369);
    test_int(ecs_get(world, e, PcgSelection)->point, 1);
    for (int i = 0; i < 3; i ++) {
        box_input_key_press(world, i ? KeyBackspace : KeyDelete, 1);
        network_ticks(world, 4);
        const PcgSelection *sel = ecs_get(world, e, PcgSelection);
        test_int(sel->site.id, 1);
        test_int(sel->site.count, i ? 2 : 3);
        test_int(sel->point, 1);
        test_int(sel->site.knots[1].x, i ? 8 : 3);
    }
    box_input_action_press(world, ecs_lookup(world, "tools.undo"), 1);
    network_ticks(world, 3);
    test_int(ecs_get(world, e, PcgSelection)->site.count, 3);
    ecs_fini(world);
}

void Pcg_network_wall_stroke(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    box_input_action_press(world, ecs_lookup(world, "tools.wall"), 1);
    network_ticks(world, 3);
    box_input_mouse_drag(world, &(box_input_sweep_t){
        .from = {420, 650}, .to = {1120, 675}, .steps = 36
    });
    network_ticks(world, 40);
    const PcgNetwork *v = ecs_get(world, e, PcgNetwork);
    test_int(ecs_vec_count(&v->sites), 3);
    const PcgSite *wall = ecs_vec_get_t(&v->sites, PcgSite, 2);
    test_int(wall->kind, Barrier);
    test_int(wall->count, 2);
    test_assert(wall->knots[1].x - wall->knots[0].x > 16);
    ecs_fini(world);
}

static bool network_match(ecs_world_t *world, ecs_entity_t e, const char *name) {
    const PcgMatches *matches = ecs_get(world, e, PcgMatches);
    ecs_entity_t signal = ecs_lookup_child(world, ecs_lookup(world, "construction"), name);
    test_assert(signal != 0);
    for (int i = 0; i < ecs_vec_count(&matches->items); i ++) {
        const PcgMatch *hit = ecs_vec_get_t(&matches->items, PcgMatch, i);
        if (hit->signal == signal) {
            return true;
        }
    }
    return false;
}

void Pcg_network_crossing_door(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    PcgNetwork *v = ecs_get_mut(world, e, PcgNetwork);
    PcgSite *sites = ecs_vec_first(&v->sites);
    sites[0].height = .85f;
    sites[1] = (PcgSite){
        .id = 2, .kind = Strip, .width = 1.5f, .count = 2,
        .payload = ecs_lookup(world, "pathBiome"), .knots = {{0, -5}, {0, 5}}
    };
    ecs_modified(world, e, PcgNetwork);
    network_ticks(world, 4);
    test_assert(!network_match(world, e, "arch"));
    test_assert(network_match(world, e, "gate"));
    box_input_action_press(world, ecs_lookup(world, "tools.door"), 1);
    box_input_mouse_move(world, 800, 466, false);
    network_ticks(world, 4);
    test_assert(ecs_has(world, ecs_lookup(world, "village.preview"), Mesh3));
    network_click(world, 800, 466);
    v = ecs_get_mut(world, e, PcgNetwork);
    test_int(ecs_vec_count(&v->sites), 3);
    sites = ecs_vec_first(&v->sites);
    test_int(sites[2].host, 1);
    test_int(sites[2].crossing, 2);
    test_int(sites[2].kind, Portal);
    network_click(world, 800, 466);
    test_int(ecs_vec_count(&ecs_get(world, e, PcgNetwork)->sites), 3);
    box_input_action_press(world, ecs_lookup(world, "tools.select"), 1);
    network_ticks(world, 4);
    network_click(world, 800, 466);
    test_int(ecs_get(world, e, PcgSelection)->site.id, 3);
    test_assert(ecs_get(world, e, PcgSelection)->site.height < 1);
    v = ecs_get_mut(world, e, PcgNetwork);
    sites = ecs_vec_first(&v->sites);
    sites[0].height = 3;
    sites[1].knots[0].x = sites[1].knots[1].x = 2;
    ecs_modified(world, e, PcgNetwork);
    network_ticks(world, 4);
    test_assert(network_match(world, e, "arch"));
    test_assert(ecs_get(world, e, PcgSelection)->site.height > 1.95f);
    network_click(world, 880, 433);
    test_int(ecs_get(world, e, PcgSelection)->site.id, 3);
    box_input_key_press(world, KeyDelete, 1);
    network_ticks(world, 4);
    test_int(ecs_vec_count(&ecs_get(world, e, PcgNetwork)->sites), 2);
    ecs_fini(world);
}

void Pcg_network_river_bend(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    PcgNetwork *v = ecs_get_mut(world, e, PcgNetwork);
    PcgSite *sites = ecs_vec_first(&v->sites);
    sites[0].height = .8f;
    sites[1] = (PcgSite){
        .id = 2, .kind = Channel, .width = 3.25f, .count = 5,
        .knots = {{0, -7}, {0, 1}, {0.25f, 2}, {1, 2.1f}, {6, 3}}
    };
    ecs_modified(world, e, PcgNetwork);
    network_ticks(world, 4);
    test_assert(!network_match(world, e, "waterArch"));
    const Mesh3 *m = ecs_get(world, ecs_lookup(world, "river"), Mesh3);
    test_assert(m != NULL);
    const vec3 *vertices = ecs_vec_first(&m->vertices);
    const uint32_t *indices = ecs_vec_first(&m->indices);
    float area = 0;
    for (int i = 0; i < ecs_vec_count(&m->indices); i += 3) {
        const float *a = vertices[indices[i]];
        const float *b = vertices[indices[i + 1]];
        const float *c = vertices[indices[i + 2]];
        float twice = (b[2]-a[2])*(c[0]-a[0]) - (b[0]-a[0])*(c[2]-a[2]);
        test_assert(twice > 0);
        area += twice / 2;
    }
    test_assert(area > 45 && area < 60);
    ecs_fini(world);
}

static void count_solves(ecs_iter_t *it) {
    int *count = it->ctx;
    (*count) ++;
}

void Pcg_network_drag_preview(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    int solves = 0;
    ecs_observer(world, {
        .query.terms = {{.id = ecs_id(PcgMatches)}},
        .events = {EcsOnSet}, .callback = count_solves, .ctx = &solves
    });
    PcgNetwork *v = ecs_get_mut(world, e, PcgNetwork);
    PcgSite *sites = ecs_vec_first(&v->sites);
    sites[0] = (PcgSite){
        .id = 1, .kind = Strip, .width = 1.4f, .count = 2,
        .payload = ecs_lookup(world, "pathBiome"), .knots = {{-5, 5}, {5, 5}}
    };
    sites[1] = (PcgSite){.id = 2, .kind = Marker, .height = 2, .width = 2};
    ecs_modified(world, e, PcgNetwork);
    network_ticks(world, 4);
    for (int i = 0; i < 2; i ++) {
        float x = i ? 800 : 680, y = i ? 411 : 580;
        network_click(world, x, y);
        test_int(ecs_get(world, e, PcgSelection)->site.id, i + 1);
        solves = 0;
        box_input_mouse_drag(world, &(box_input_sweep_t){
            .from = {x, y}, .to = {x+120, y+20}, .steps = 12
        });
        network_ticks(world, 7);
        test_int(solves, 0);
        const PcgSelection *s = ecs_get(world, e, PcgSelection);
        test_assert(i ? s->site.x > .5f : s->site.knots[0].x > -4.5f);
        network_ticks(world, 10);
        test_int(solves, 1);
        test_assert(fabs(ecs_get(world, ecs_lookup(world, "village.selected"), Position)->x) < .001f);
    }
    ecs_fini(world);
}

void Pcg_network_jetty(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    PcgNetwork *v = ecs_get_mut(world, e, PcgNetwork);
    PcgSite *sites = ecs_vec_first(&v->sites);
    sites[0] = (PcgSite){
        .id = 1, .kind = Gable, .width = 4, .depth = 3, .height = 3, .open = true
    };
    sites[1] = (PcgSite){
        .id = 2, .kind = Gable, .width = 5.5f, .depth = 4.4f, .height = 3, .elevation = 3, .pitch = 2
    };
    ecs_modified(world, e, PcgNetwork);
    network_ticks(world, 4);
    const Mesh3 *m = ecs_get(world, ecs_lookup(world, "village.structures"), Mesh3);
    test_assert(m != NULL);
    const vec3 *vertices = ecs_vec_first(&m->vertices);
    bool brace = false;
    for (int i = 0; i < ecs_vec_count(&m->vertices); i ++) {
        const float *v = vertices[i];
        if (fabsf(v[2]) > 1.69f && v[1] < 2.75f) {
            test_assert(v[1] > 1.8f);
            brace = true;
        }
    }
    test_assert(brace);
    ecs_fini(world);
}

void Pcg_network_timber_roof(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    ecs_entity_t finish = ecs_new(world);
    ecs_set(world, finish, PcgFinish, {.frame = {0, 255, 0}, .roof = {255, 0, 0}});
    PcgNetwork *v = ecs_get_mut(world, e, PcgNetwork);
    ecs_vec_clear(&v->sites);
    *ecs_vec_append_t(NULL, &v->sites, PcgSite) = (PcgSite){
        .id = 128, .kind = Hip, .timber = true, .width = 3.61f,
        .height = 2.56f, .pitch = 2.36f, .finish = finish
    };
    ecs_modified(world, e, PcgNetwork);
    network_ticks(world, 4);
    const Mesh3 *m = ecs_get(world, ecs_lookup(world, "village.structures"), Mesh3);
    test_assert(m != NULL);
    const vec3 *vertices = ecs_vec_first(&m->vertices);
    const vec4 *colors = ecs_vec_first(&m->data0);
    int checked = 0;
    for (int i = 0; i < ecs_vec_count(&m->vertices); i ++) {
        const float *v = vertices[i];
        if (colors[i][1] < .9f || colors[i][0] > .01f) {
            continue;
        }
        float r = fmaxf(fabsf(v[0]), fabsf(v[2]));
        test_assert(v[1] <= 2.56f + 2.36f * (1 - r / 1.805f) + .001f);
        checked ++;
    }
    test_assert(checked > 0);
    ecs_fini(world);
}

void Pcg_network_drapes(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    PcgNetwork *v = ecs_get_mut(world, e, PcgNetwork);
    ecs_vec_clear(&v->sites);
    for (int i = 0; i < 2; i ++) {
        *ecs_vec_append_t(NULL, &v->sites, PcgSite) = (PcgSite){
            .id = i + 1, .kind = Gable, .x = i ? 3.7f : -3.7f, .width = 3,
            .depth = 3, .height = 3.4f, .pitch = 1.8f
        };
        *ecs_vec_append_t(NULL, &v->sites, PcgSite) = (PcgSite){
            .id = i + 3, .kind = ApertureSite, .host = i + 1, .side = i ? 3 : 1,
            .u = .5f, .elevation = 1.5f
        };
    }
    ecs_modified(world, e, PcgNetwork);
    network_ticks(world, 4);
    test_assert(network_match(world, e, "laundry"));
    ecs_entity_t slot = ecs_lookup(world, "slotLaundry");
    for (int pass = 0; pass < 2; pass ++) {
        PcgDrape *style = ecs_get_mut(world, slot, PcgDrape);
        test_assert(style != NULL);
        style->fold = pass ? .08f : 0;
        ecs_modified(world, slot, PcgDrape);
        network_ticks(world, 3);
        const Mesh3 *mesh = ecs_get(world, ecs_lookup(world, "village.spans"), Mesh3);
        test_assert(mesh != NULL);
        const vec3 *pos = ecs_vec_first(&mesh->vertices);
        const vec4 *colors = ecs_vec_first(&mesh->data0);
        unsigned palette = 0;
        float depth = 0;
        for (int i = 0; i < ecs_vec_count(&mesh->vertices); i ++) {
            for (int j = 0; j < 4; j ++) {
                rgb c = style->cloth[j];
                if (fabsf(colors[i][0] * 255 - c.r) < .01f &&
                    fabsf(colors[i][1] * 255 - c.g) < .01f &&
                    fabsf(colors[i][2] * 255 - c.b) < .01f) {
                    palette |= 1u << j;
                    depth = fmaxf(depth, fabsf(pos[i][2]));
                }
            }
        }
        test_int(palette, 15);
        test_assert(pass ? depth > .15f : depth < .001f);
    }
    ecs_fini(world);
}

void Pcg_network_channel_depth(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    PcgNetwork *net = ecs_get_mut(world, e, PcgNetwork);
    ecs_vec_set_count_t(NULL, &net->sites, PcgSite, 1);
    PcgSite *channel = ecs_vec_first(&net->sites);
    *channel = (PcgSite){
        .id = 1, .kind = Channel, .width = 3, .depth = .2f, .count = 2,
        .knots = {{-2, 0}, {2, 0, .depth = 1.2f}}
    };
    ecs_modified(world, e, PcgNetwork);
    network_ticks(world, 4);
    const Mesh3 *mesh = ecs_get(world, ecs_lookup(world, "river"), Mesh3);
    test_assert(mesh != NULL);
    const vec3 *v = ecs_vec_first(&mesh->vertices);
    float lo = 0, hi = 0;
    for (int i = 0; i < ecs_vec_count(&mesh->vertices); i ++) {
        lo = fminf(lo, v[i][0]);
        hi = fmaxf(hi, v[i][0]);
    }
    test_assert(lo < -3.45f && hi > 3.45f);
    ecs_iter_t it = ecs_each(world, TerrainModifier);
    int paths = 0;
    while (ecs_each_next(&it)) {
        for (int i = 0; i < it.count; i ++) {
            const Path3D *path = ecs_get(world, it.entities[i], Path3D);
            if (path) {
                const TerrainModifier *mod = ecs_get(world, it.entities[i], TerrainModifier);
                test_int(mod->target, TargetPath);
                test_assert(fabsf(mod->width + 2 * mod->falloff - 3) < .001f);
                const PathSegment3D *line = ecs_vec_first(&path->segments);
                int n = ecs_vec_count(&path->segments);
                test_assert(fabsf(path->start[1] + .225f) < .001f);
                test_assert(fabsf(line[n / 2 - 1].end[1] + .725f) < .001f);
                test_assert(fabsf(line[n - 1].end[1] + 1.225f) < .001f);
                paths ++;
            }
        }
    }
    test_int(paths, 1);
    network_click(world, 800, 480);
    network_click(world, 720, 476);
    ecs_set(world, e, PcgAdjustment, {ecs_lookup(world, "tools.pointDepth"), .51f, true});
    network_ticks(world, 4);
    const PcgSelection *sel = ecs_get(world, e, PcgSelection);
    test_assert(sel->overridden);
    test_assert(fabsf(sel->site.knots[0].depth - .51f) < .001f);
    box_input_action_press(world, ecs_lookup(world, "tools.defaultHeight"), 1);
    network_ticks(world, 4);
    sel = ecs_get(world, e, PcgSelection);
    test_assert(!sel->overridden);
    test_assert(fabsf(sel->point_height - .2f) < .001f);
    ecs_fini(world);
}

void Pcg_network_lantern_clock(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    PcgNetwork *net = ecs_get_mut(world, e, PcgNetwork);
    *ecs_vec_append_t(NULL, &net->sites, PcgSite) = (PcgSite){
        .id = 3, .kind = Mount, .z = .4f, .payload = ecs_lookup(world, "slotPole")
    };
    ecs_modified(world, e, PcgNetwork);
    ecs_entity_t sun = ecs_lookup(world, "sun");
    for (int i = 0; i < 3; i ++) {
        ecs_get_mut(world, sun, TimeOfDay)->hour = i == 1 ? 23 : 12;
        ecs_modified(world, sun, TimeOfDay);
        network_ticks(world, 5);
        ecs_iter_t it = ecs_each(world, PointLight);
        int lit = 0;
        while (ecs_each_next(&it)) {
            const PointLight *lights = ecs_field(&it, PointLight, 0);
            for (int j = 0; j < it.count; j ++) {
                lit += lights[j].intensity > 0;
            }
        }
        test_int(lit, i == 1);
    }
    ecs_fini(world);
}

void Pcg_network_door_style(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    PcgNetwork *net = ecs_get_mut(world, e, PcgNetwork);
    PcgSite *sites = ecs_vec_first(&net->sites);
    sites[0] = (PcgSite){.id = 1, .kind = Portal, .host = 2, .u = .5f, .inset = .3f};
    ecs_modified(world, e, PcgNetwork);
    network_ticks(world, 4);
    network_click(world, 640, 385);
    test_int(ecs_get(world, e, PcgSelection)->site.id, 1);
    const char *actions[] = {"tools.doorRound", "tools.doorPointed", "tools.doorFlat"};
    for (int i = 0; i < 3; i ++) {
        box_input_action_press(world, ecs_lookup(world, actions[i]), 1);
        network_ticks(world, 4);
        test_int(ecs_get(world, e, PcgSelection)->site.door_style, DoorRound + i);
        const Mesh3 *m = ecs_get(world, ecs_lookup(world, "village.selected"), Mesh3);
        test_assert(m != NULL);
        const vec3 *v = ecs_vec_first(&m->vertices);
        const vec4 *data = ecs_vec_first(&m->data0);
        float spring = 0;
        for (int j = 0; j < ecs_vec_count(&m->vertices); j ++) {
            if (data[j][3] == 7) {
                test_assert(fabsf(v[j][2] + 3.28f) < .001f);
                if (fabsf(v[j][0] + 4) > .469f) {
                    spring = fmaxf(spring, v[j][1]);
                }
            }
        }
        float expected[] = {1.71f, 1.5502f, 2.18f};
        test_assert(fabsf(spring - expected[i]) < .001f);
    }
    ecs_fini(world);
}

void Pcg_network_wall_width(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    ecs_entity_t lamp = ecs_lookup(world, "slotLamp");
    for (int i = 0; i < 2; i ++) {
        PcgNetwork *net = ecs_get_mut(world, e, PcgNetwork);
        PcgSite *sites = ecs_vec_first(&net->sites);
        float width = i ? .26f : .44f;
        sites[0].width = width;
        sites[0].knots[0].height = 4.5f;
        sites[0].knots[3].height = 1.5f;
        sites[1] = (PcgSite){.id = 2, .kind = Mount, .z = .4f};
        ecs_modified(world, e, PcgNetwork);
        network_ticks(world, 4);
        const Mesh3 *mesh = ecs_get(world, ecs_lookup(world, "village.routes"), Mesh3);
        test_assert(mesh != NULL);
        const vec3 *v = ecs_vec_first(&mesh->vertices);
        float side = 0;
        for (int j = 0; j < ecs_vec_count(&mesh->vertices); j ++) {
            side = fmaxf(side, fabsf(v[j][2]));
        }
        test_assert(fabsf(side - (width + .14f) * .5f) < .001f);
        const PcgSockets *out = ecs_get(world, e, PcgSockets);
        const PcgSocket *sockets = ecs_vec_first(&out->points);
        int lamps = 0;
        for (int j = 0; j < ecs_vec_count(&out->points); j ++) {
            if (sockets[j].kind == lamp) {
                test_assert(sockets[j].position[2] > side + .15f);
                lamps ++;
            }
        }
        test_int(lamps, 1);
    }
    ecs_fini(world);
}

void Pcg_network_point_width(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    PcgNetwork *net = ecs_get_mut(world, e, PcgNetwork);
    ecs_vec_set_count_t(NULL, &net->sites, PcgSite, 1);
    PcgSite *channel = ecs_vec_first(&net->sites);
    *channel = (PcgSite){
        .id = 1, .kind = Channel, .width = 1, .count = 2,
        .knots = {{-2, 0, .depth = .35f}, {2, 0, .width = 3}}
    };
    ecs_modified(world, e, PcgNetwork);
    network_ticks(world, 4);
    const Mesh3 *mesh = ecs_get(world, ecs_lookup(world, "river"), Mesh3);
    test_assert(mesh != NULL);
    const vec3 *v = ecs_vec_first(&mesh->vertices);
    float lo = 0, hi = 0;
    for (int i = 0; i < ecs_vec_count(&mesh->vertices); i ++) {
        lo = fminf(lo, v[i][0]);
        hi = fmaxf(hi, v[i][0]);
    }
    test_assert(fabsf(lo + 2.5f) < .01f && fabsf(hi - 3.5f) < .01f);
    network_click(world, 800, 480);
    network_click(world, 720, 476);
    ecs_set(world, e, PcgAdjustment, {ecs_lookup(world, "tools.pointWidth"), 2, true});
    network_ticks(world, 4);
    const PcgSelection *sel = ecs_get(world, e, PcgSelection);
    test_assert(sel->width_overridden && sel->overridden);
    test_int(sel->point_width, 2);
    test_int(sel->site.width, 1);
    box_input_action_press(world, ecs_lookup(world, "tools.defaultWidth"), 1);
    network_ticks(world, 4);
    sel = ecs_get(world, e, PcgSelection);
    test_assert(!sel->width_overridden && sel->varying_width);
    test_int(sel->point_width, 1);
    test_assert(fabsf(sel->point_height - .35f) < .001f);
    box_input_action_press(world, ecs_lookup(world, "tools.resetWidths"), 1);
    network_ticks(world, 4);
    sel = ecs_get(world, e, PcgSelection);
    test_assert(!sel->varying_width && sel->profiled);
    test_int(ecs_count(world, TerrainPathScale), 0);
    box_input_action_press(world, ecs_lookup(world, "tools.undo"), 1);
    network_ticks(world, 4);
    test_int(ecs_count(world, TerrainPathScale), 1);
    ecs_fini(world);
}

void Pcg_network_road_width(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = network_workbench(world);
    PcgNetwork *net = ecs_get_mut(world, e, PcgNetwork);
    ecs_vec_set_count_t(NULL, &net->sites, PcgSite, 1);
    PcgSite *road = ecs_vec_first(&net->sites);
    *road = (PcgSite){
        .id = 1, .kind = Strip, .width = 1, .count = 2,
        .payload = ecs_lookup(world, "pathBiome"),
        .knots = {{-2, 0}, {2, 0, .width = 2.5f}}
    };
    ecs_modified(world, e, PcgNetwork);
    network_ticks(world, 4);
    test_int(ecs_count(world, TerrainPathScale), 1);
    ecs_iter_t it = ecs_each(world, TerrainPathScale);
    while (ecs_each_next(&it)) {
        const TerrainPathScale *scale = ecs_field(&it, TerrainPathScale, 0);
        const TerrainArea *area = ecs_get(world, it.entities[0], TerrainArea);
        const Path2D *path = ecs_get(world, it.entities[0], Path2D);
        test_assert(area != NULL && path != NULL);
        int n = ecs_vec_count(&scale->values);
        test_int(n, ecs_vec_count(&path->segments) + 1);
        const float *s = ecs_vec_first(&scale->values);
        test_assert(fabsf(s[0] * area->width - 1) < .001f);
        test_assert(fabsf(s[n / 2] * area->width - 1.75f) < .001f);
        test_assert(fabsf(s[n - 1] * area->width - 2.5f) < .001f);
    }
    network_click(world, 880, 500);
    test_int(ecs_get(world, e, PcgSelection)->site.id, 1);
    network_click(world, 800, 476);
    network_click(world, 800, 476);
    const PcgSelection *sel = ecs_get(world, e, PcgSelection);
    test_int(sel->site.count, 3);
    test_int(sel->point, 1);
    test_assert(fabsf(sel->point_width - 1.75f) < .01f);
    ecs_fini(world);
}
