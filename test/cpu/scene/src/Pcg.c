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
#include "../geometry/mesh_cache.h"
#include "render.h"
#include "stats.h"
#include <box_render_null.h>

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
    pl->placement.scale.min = 2;
    pl->placement.scale.max = 3;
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


void Pcg_template_interfaces(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_templates.flecs");
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_progress(world, 0);
    ecs_entity_t rail = ecs_lookup(world, "sheet.rail");
    const PcgSpan *span = ecs_get_id(world, rail, ecs_lookup(world, "Track"));
    test_assert(span != NULL);
    test_flt(span->length, 8);
    test_flt(span->max_width, 3);
    PcgSection mid = box_pcg_section(world, rail, 4);
    test_flt(mid.width, 2);
    test_flt(mid.height, 3);
    ecs_entity_t panel = ecs_lookup(world, "sheet.panel");
    const PcgRegion *r = ecs_get_id(world, panel, ecs_lookup(world, "Panel"));
    test_assert(r != NULL);
    test_flt(r->width, 6);
    test_flt(r->depth, 4);
    test_assert(r->seed != 0);
    PcgNear near = box_pcg_nearest(world, ecs_lookup(world, "Panel"), (vec3){10, 0, 3}, 2);
    test_uint(near.entity, panel);
    test_flt(near.distance, 1);
    test_flt(near.top, 4);
    PcgHit hit = box_pcg_raycast(world, ecs_lookup(world, "Panel"), (vec3){10, 7, 1},
        (vec3){0, -1, 0});
    test_assert(hit.hit);
    test_flt(hit.distance, 3);
    ecs_fini(world);
}

void Pcg_contact_reconcile(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_templates.flecs");
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_progress(world, 0);
    ecs_entity_t type = ecs_lookup(world, "Marker");
    ecs_entity_t bar = ecs_lookup(world, "sheet.bar");
    ecs_entity_t rail = ecs_lookup(world, "sheet.rail");
    ecs_entity_t pad = ecs_lookup(world, "Pad");
    test_int(ecs_count_id(world, type), 1);
    test_int(ecs_count_id(world, pad), 1);
    ecs_iter_t it = ecs_each_id(world, type);
    test_assert(ecs_each_next(&it));
    ecs_entity_t marker = it.entities[0];
    ecs_iter_fini(&it);
    const PcgCrossing *cross = ecs_get_id(world, marker, type);
    test_uint(cross->host, rail);
    test_uint(cross->other, bar);
    test_uint(ecs_get_parent(world, marker), rail);
    test_flt(cross->station, 4);
    test_flt(ecs_get(world, marker, IcoSphere)->radius, 0.35f);
    it = ecs_each_id(world, pad);
    test_assert(ecs_each_next(&it));
    ecs_entity_t socket = it.entities[0];
    ecs_iter_fini(&it);
    test_uint(ecs_get_parent(world, socket), ecs_lookup(world, "sheet.panel.pad"));
    test_flt(ecs_get(world, socket, Box)->x, 0.7f);
    ecs_set(world, bar, Position, {1, 0, 0});
    ecs_progress(world, 0);
    test_assert(ecs_is_alive(world, marker));
    test_flt(((const PcgCrossing*)ecs_get_id(world, marker, type))->station, 5);
    ecs_set(world, bar, Position, {10, 0, 0});
    ecs_progress(world, 0);
    test_assert(!ecs_is_alive(world, marker));
    test_assert(ecs_is_alive(world, socket));
    ecs_fini(world);
}

void Pcg_claim_priority_and_attach(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_templates.flecs");
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_progress(world, 0);
    ecs_entity_t claim = ecs_lookup(world, "Reserve");
    ecs_entity_t clamp = ecs_lookup(world, "Clamp");
    test_int(ecs_count_id(world, claim), 1);
    test_int(ecs_count_id(world, clamp), 1);
    ecs_iter_t it = ecs_each_id(world, claim);
    test_assert(ecs_each_next(&it));
    ecs_entity_t winner = it.entities[0];
    ecs_iter_fini(&it);
    test_uint(ecs_get_parent(world, winner), ecs_lookup(world, "sheet.high"));
    test_flt(ecs_get(world, winner, Box)->x, 2);
    ecs_remove(world, ecs_lookup(world, "sheet.high"), PcgClaim);
    ecs_set(world, ecs_lookup(world, "sheet.clamp"), Position, {50, 0, 0});
    ecs_progress(world, 0);
    test_assert(!ecs_is_alive(world, winner));
    test_int(ecs_count_id(world, claim), 1);
    test_int(ecs_count_id(world, clamp), 0);
    it = ecs_each_id(world, claim);
    test_assert(ecs_each_next(&it));
    test_uint(ecs_get_parent(world, it.entities[0]), ecs_lookup(world, "sheet.low"));
    ecs_iter_fini(&it);
    ecs_fini(world);
}

void Pcg_clear_and_plumb(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_templates.flecs");
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_entity_t panel = ecs_lookup(world, "sheet.panel");
    ecs_entity_t type = ecs_lookup(world, "Panel");
    ecs_entity_t post = ecs_new(world);
    ecs_set(world, post, Box, {1, 1, 1});
    ecs_set(world, post, Position, {10, 6.5, 0});
    ecs_set(world, post, Plumb, {.types = {type}});
    ecs_entity_t item = ecs_new(world);
    ecs_set(world, item, Position, {10, 0, 2.1});
    ecs_set(world, item, PcgClear, {.radius = 0.2f, .types = {type}});
    ecs_entity_t child = ecs_new_w_pair(world, EcsChildOf, item);
    ecs_set(world, child, Box, {1, 1, 1});
    ecs_progress(world, 0);
    test_assert(ecs_has_id(world, item, EcsDisabled));
    test_assert(ecs_has_id(world, child, EcsDisabled));
    test_flt(ecs_get(world, post, Box)->y, 3);
    test_flt(ecs_get(world, post, Position)->y, 5.5);
    ecs_progress(world, 0);
    test_assert(ecs_has_id(world, child, EcsDisabled));
    ecs_set(world, panel, Position, {40, 0, 0});
    ecs_progress(world, 0);
    test_assert(!ecs_has_id(world, item, EcsDisabled));
    test_assert(!ecs_has_id(world, child, EcsDisabled));
    test_flt(ecs_get(world, post, Box)->y, 7);
    test_flt(ecs_get(world, post, Position)->y, 3.5);
    ecs_fini(world);
}

void Pcg_runs_and_links(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_templates.flecs");
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    test_int(ecs_script_run(world, "runs",
        "using box.world\nusing box.transform\n"
        "template PartA : pcg.Span {}\ntemplate PartB : pcg.Span {}\n"
        "template Wire : pcg.Span {}\n"
        "sheet { rail { pcg.Runs: {breaks: [3], emit: [PartA, PartB]} }\n"
        "  socket { Position: {11, 2, 6}; Rotation: {0, 3.14159265, 0};"
        " pcg.SocketFrame: {kind: Joint} } }\n"
        "Assembly { wires { pcg.Link: {kind: Joint, length: {2, 6}, sag: 0.1,"
        " facing: 0.8, emit: Wire} } }\n", NULL), 0);
    ecs_progress(world, 0);
    ecs_entity_t a = ecs_lookup(world, "PartA"), b = ecs_lookup(world, "PartB");
    test_int(ecs_count_id(world, a), 1);
    test_int(ecs_count_id(world, b), 1);
    ecs_iter_t it = ecs_each_id(world, b);
    test_assert(ecs_each_next(&it));
    ecs_entity_t part = it.entities[0];
    ecs_iter_fini(&it);
    test_flt(((const PcgSpan*)ecs_get_id(world, part, b))->length, 4);
    test_flt(box_pcg_section(world, part, 0).height, 3);
    ecs_entity_t wire = ecs_lookup(world, "Wire");
    test_int(ecs_count_id(world, wire), 1);
    it = ecs_each_id(world, wire);
    test_assert(ecs_each_next(&it));
    ecs_entity_t cable = it.entities[0];
    ecs_iter_fini(&it);
    float length = ((const PcgSpan*)ecs_get_id(world, cable, wire))->length;
    test_assert(length > 4);
    test_assert(fabsf(box_pcg_section(world, cable, length / 2).position[1] + 0.5f) < 0.01f);
    ecs_set(world, ecs_lookup(world, "sheet.socket"), Position, {11, 2, 20});
    ecs_progress(world, 0);
    test_assert(!ecs_is_alive(world, cable));
    test_assert(ecs_is_alive(world, part));
    ecs_fini(world);
}

void Pcg_cutout_retarget(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t host = ecs_new(world);
    ecs_set(world, host, Position, {3, 0, 0});
    ecs_set(world, host, Box, {6, 4, 1});
    ecs_entity_t cut = ecs_new_w_pair(world, EcsChildOf, host);
    ecs_set(world, cut, Position, {1, 0, 0});
    ecs_set(world, cut, Cylinder, {.length = 4, .radius = 0.5f});
    ecs_set(world, cut, Cutout, {.mode = CutProjected, .axis = CutY});
    for (int i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
    }
    uint32_t at = ecs_get(world, host, ShapeMesh)->cuts;
    test_assert(at != 0);
    test_assert(box_cut_contains(world, at, (vec3){4, 1, 0}));
    test_assert(!box_cut_contains(world, at, (vec3){4.4f, 1, 0.4f}));
    test_int(ecs_get(world, cut, ShapeMesh)->cuts, 0);
    ecs_remove(world, cut, Cutout);
    ecs_progress(world, 0);
    test_int(ecs_get(world, host, ShapeMesh)->cuts, 0);
    ecs_fini(world);
}

void Pcg_nested_templates(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    const char *code =
        "using box.world\nusing box.geometry\n"
        "template Left {\n"
        "  prop size: f32 = 2\n"
        "  template part : pcg.Claimed {\n"
        "    prop extent: f32 = 1\n"
        "    Box: {extent, height, 1}\n"
        "  }\n"
        "  pcg.Claim: {size: {1, 3, 1}, force: true, emit: part(extent: size)}\n"
        "}\n"
        "template Right {\n"
        "  template part : pcg.Claimed { Box: {width, height, 4} }\n"
        "  pcg.Claim: {size: {3, 3, 1}, force: true, emit: part}\n"
        "}\n"
        "Left first(size: 5)\nRight second()\n";
    test_int(ecs_script_run(world, "scoped", code, NULL), 0);
    ecs_progress(world, 0);
    test_uint(ecs_lookup(world, "part"), 0);
    ecs_entity_t a = ecs_lookup(world, "first.out_0000000000000001");
    ecs_entity_t b = ecs_lookup(world, "second.out_0000000000000001");
    test_assert(a != 0 && b != 0);
    test_flt(ecs_get(world, a, Box)->x, 5);
    test_flt(ecs_get(world, b, Box)->x, 3);
    test_flt(ecs_get(world, b, Box)->z, 4);
    ecs_fini(world);
}

void Pcg_script_editor(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    char *path = box_app_locate("etc/scenes/pcg-medieval/autumn-square.flecs");
    ecs_entity_t scene = ecs_script(world, {
        .entity = ecs_entity(world, {.name = "study"}), .filename = path
    });
    ecs_os_free(path);
    test_assert(ecs_get(world, scene, EcsScript)->error == NULL);
    ecs_progress(world, 0);
    ecs_entity_t original = ecs_lookup(world, "ground.village.house_3");
    test_assert(original != 0);
    uint32_t mesh = ecs_get(world, original, ShapeMesh)->mesh;
    test_assert(ecs_script(world, {.code = "async {\n"
        "const a = edit_create(tools.house, ground, {0, 0, 8})\n"
        "adjust(tools.height, 4.7, true)\n" "}\n"}) != 0);
    ecs_progress(world, 0);
    ecs_entity_t current = ecs_lookup(world, "editor");
    ecs_entity_t state = ecs_lookup(world, "Workbench");
    ecs_entity_t selected = ((const ecs_entity_t*)ecs_get_id(world, current, state))[1];
    test_assert(selected != 0);
    test_flt(ecs_get(world, selected, Shell)->height, 4.7f);
    test_assert(ecs_script(world, {.code = "async {\n"
        "edit_history(true)\n" "}\n"}) != 0);
    ecs_progress(world, 0);
    test_flt(ecs_get(world, selected, Shell)->height, 2.86f);
    test_assert(ecs_script(world, {.code = "async {\n"
        "edit_history(false)\n" "}\n"}) != 0);
    ecs_progress(world, 0);
    test_flt(ecs_get(world, selected, Shell)->height, 4.7f);
    test_assert(ecs_script(world, {.code = "async {\n"
        "const e = editor[Workbench].selected\n"
        "const d = edit_create(tools.door, e, {0, 1, 9.8})\nedit_remove(e)\n" "}\n"}) != 0);
    ecs_progress(world, 0);
    test_assert(!ecs_is_alive(world, selected));
    test_assert(ecs_script(world, {.code = "async {\n"
        "edit_history(true)\n" "}\n"}) != 0);
    ecs_progress(world, 0);
    selected = ((const ecs_entity_t*)ecs_get_id(world, current, state))[1];
    test_assert(ecs_is_alive(world, selected));
    test_flt(ecs_get(world, selected, Shell)->height, 4.7f);
    test_assert(ecs_script(world, {.code = "async {\n"
        "const w = edit_create(tools.wall, ground, {-1, 0, 6})\n"
        "edit_path(w, 1, {5, 0, 8}, 0)\nedit_insert(w, {3, 0, 5})\n"
        "adjust(tools.pointHeight, 3.6, true)\n" "}\n"}) != 0);
    ecs_progress(world, 0);
    selected = ((const ecs_entity_t*)ecs_get_id(world, current, state))[1];
    const PathPoints *points = ecs_get(world, selected, PathPoints);
    test_int(ecs_vec_count(&points->points), 3);
    test_flt(ecs_vec_get_t(&points->points, PathPoint, 1)->height, 3.6f);
    test_assert(ecs_is_alive(world, original));
    test_uint(ecs_get(world, original, ShapeMesh)->mesh, mesh);
    ecs_fini(world);
}

void Pcg_projected_mesh(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "project",
        "using box.geometry\nusing box.transform\n"
        "surface { Position: {}; Box: {5, 5, 3}\n"
        "  mask { Position: {}\n"
        "    Mesh3: {vertices: [{-1, -1, 0}, {1, -1, 0}, {-1, 1, 0}]}\n"
        "    Cutout: {mode: CutProjected, axis: CutZ, depth: 1}\n"
        "  }\n}\n", NULL), 0);
    ecs_entity_t target = ecs_lookup(world, "surface");
    ecs_entity_t shape = ecs_lookup(world, "surface.mask");
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    uint32_t at = ecs_get(world, target, ShapeMesh)->cuts;
    test_assert(at != 0);
    test_assert(box_cut_contains(world, at, (vec3){-0.4f, -0.4f, 0.3f}));
    test_assert(!box_cut_contains(world, at, (vec3){0.4f, 0.4f, 0}));
    test_assert(!box_cut_contains(world, at, (vec3){-0.4f, -0.4f, 1}));
    test_assert(!ecs_has(world, target, AlphaCutoff));
    ecs_set(world, shape, Position, {1, 1, 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    at = ecs_get(world, target, ShapeMesh)->cuts;
    test_assert(!box_cut_contains(world, at, (vec3){-0.4f, -0.4f, 0}));
    test_assert(box_cut_contains(world, at, (vec3){0.4f, 0.4f, 0}));
    ecs_fini(world);
}

void Pcg_divide_and_update(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "divide",
        "using box.world\nusing box.geometry\n"
        "template LineBand : pcg.Span {}\n"
        "template Pillar : pcg.Socket {\n"
        "  prop tall: f32 = 1\n  Box: {0.2, tall, 0.2}\n}\n"
        "template Interval : pcg.Span {}\n"
        "pcg.Rule Repeat { pcg.Along: {mode: AlongDivide, spacing: 1,"
        " items: [{Pillar(tall: 3), 0, 1}], segment: Interval} }\n"
        "LineBand band(width: 0.2) {\n"
        " Path3D: {segments: [{kind: Line, end: {2.25, 0, 0}}]}\n"
        " pcg.Area: {rule: Repeat}\n}\n", NULL), 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_entity_t pillar = ecs_lookup(world, "Pillar");
    ecs_entity_t interval = ecs_lookup(world, "Interval");
    test_int(ecs_count_id(world, pillar), 4);
    test_int(ecs_count_id(world, interval), 3);
    ecs_iter_t it = ecs_each_id(world, interval);
    while (ecs_each_next(&it)) {
        for (int i = 0; i < it.count; i ++) {
            const PcgSpan *span = ecs_get_id(world, it.entities[i], interval);
            test_flt(span->length, 0.75f);
        }
    }
    it = ecs_each_id(world, pillar);
    test_assert(ecs_each_next(&it));
    ecs_entity_t first = it.entities[0];
    ecs_iter_fini(&it);
    test_flt(ecs_get(world, first, Box)->y, 3);
    test_int(ecs_script_run(world, "update",
        "using box.world\nRepeat { pcg.Along: {mode: AlongDivide, spacing: 1,"
        " items: [{Pillar(tall: 5), 0, 1}], segment: Interval} }", NULL), 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_assert(ecs_is_alive(world, first));
    test_flt(ecs_get(world, first, Box)->y, 5);
    test_int(ecs_count_id(world, interval), 3);
    ecs_fini(world);
}

void Pcg_divide_rotated_parent(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "rotated",
        "using box.world\nusing box.geometry\nusing box.transform\n"
        "template LineBand : pcg.Span {}\n"
        "template Pillar : pcg.Socket {}\n"
        "template Interval : pcg.Span {}\n"
        "pcg.Rule Repeat { pcg.Along: {mode: AlongDivide, spacing: 1,"
        " items: [{Pillar, 0, 1}], segment: Interval} }\n"
        "block { Position: {10, 0, 5}; Rotation: {0, 1.5707963, 0}\n"
        " LineBand band(width: 0.2) {\n"
        "  Path3D: {start: {1, 0, 2}, segments: [{kind: Line, end: {3, 0, 2}}]}\n"
        "  pcg.Area: {rule: Repeat}\n }\n}\n", NULL), 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_entity_t pillar = ecs_lookup(world, "Pillar");
    ecs_entity_t interval = ecs_lookup(world, "Interval");
    test_int(ecs_count_id(world, pillar), 3);
    test_int(ecs_count_id(world, interval), 2);
    ecs_iter_t it = ecs_each_id(world, pillar);
    while (ecs_each_next(&it)) {
        for (int i = 0; i < it.count; i ++) {
            const Position *p = ecs_get(world, it.entities[i], Position);
            const PcgSocket *socket = ecs_get_id(world, it.entities[i], pillar);
            test_assert(fabs(p->x - (1 + socket->index)) < 0.001f);
            test_assert(fabs(p->z - 2) < 0.001f);
        }
    }
    it = ecs_each_id(world, interval);
    while (ecs_each_next(&it)) {
        for (int i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            const Rotation *r = ecs_get(world, e, Rotation);
            test_assert(fabsf(sinf(r->y)) < 0.001f);
            test_assert(cosf(r->y) > 0);
            test_assert(fabsf(box_pcg_section(world, e, 1).position[0] - 1) < 0.001f);
        }
    }
    ecs_fini(world);
}

void Pcg_link_clearance(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "clearance",
        "using box.world\nusing box.transform\n"
        "Port {}\ntemplate LineBody : pcg.Span {}\n"
        "pcg.Rule Lines { pcg.Link: {kind: Port, rise: 1, sag: 0.11, sag_max: 0.55,"
        " clearance: 0.48, emit: LineBody} }\n"
        "area { pcg.Area: {rule: Lines}\n"
        " a { Position: {0, 1.2, 0}; pcg.SocketFrame: {kind: Port} }\n"
        " b { Position: {0, 0.58, 4}; Rotation: {0, 3.14159265, 0}; pcg.SocketFrame: {kind: Port} }\n}\n", NULL), 0);
    ecs_entity_t body = ecs_lookup(world, "LineBody");
    ecs_entity_t b = ecs_lookup(world, "area.b");
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, body), 0);
    ecs_set(world, b, Position, {0, 1.2, 4});
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, body), 1);
    ecs_set(world, b, Position, {0, 2.3, 4});
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, body), 0);
    ecs_fini(world);
}

void Pcg_link_pairing(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "pairing",
        "using box.world\nusing box.transform\n"
        "Port {}\ntemplate Cable : pcg.Span {}\n"
        "pcg.Rule Lines { pcg.Link: {kind: Port, facing: 0.8, emit: Cable} }\n"
        "area { pcg.Area: {rule: Lines}\n"
        " a { Position: {0, 2, 0}; pcg.SocketFrame: {kind: Port} }\n"
        " b { Position: {0, 2, 2}; pcg.SocketFrame: {kind: Port} }\n"
        " c { Position: {0, 2, 4}; Rotation: {0, 3.14159265, 0}; pcg.SocketFrame: {kind: Port} }\n}\n", NULL), 0);
    ecs_progress(world, 0);
    ecs_entity_t cable = ecs_lookup(world, "Cable");
    test_int(ecs_count_id(world, cable), 1);
    ecs_iter_t it = ecs_each_id(world, cable);
    test_assert(ecs_each_next(&it));
    test_flt(((const PcgSpan*)ecs_get_id(world, it.entities[0], cable))->length, 2);
    ecs_iter_fini(&it);
    ecs_fini(world);
}

static ecs_world_t *pcg_editor_scene(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    char *path = box_app_locate("etc/scenes/pcg-medieval/harvest-square.flecs");
    ecs_entity_t scene = ecs_script(world, {
        .entity = ecs_entity(world, {.name = "study"}), .filename = path
    });
    ecs_os_free(path);
    test_assert(ecs_get(world, scene, EcsScript)->error == NULL);
    ecs_progress(world, 0.016f);
    return world;
}

void Pcg_harvest_square_link(void) {
    ecs_world_t *world = pcg_editor_scene();
    ecs_entity_t laundry = ecs_lookup(world, "Laundry");
    test_assert(laundry != 0);
    test_int(ecs_count_id(world, laundry), 1);
    ecs_iter_t it = ecs_each_id(world, laundry);
    test_assert(ecs_each_next(&it));
    ecs_entity_t line = it.entities[0];
    ecs_iter_fini(&it);
    const WorldTransform *t = ecs_get(world, line, WorldTransform);
    test_assert(t != NULL);
    const PcgSpan *span = ecs_get_id(world, line, laundry);
    PcgSection end = box_pcg_section(world, line, span->length);
    dvec3 other;
    box_transform_point(t, end.position, other);
    const double *tower = t->position[0] < other[0] ? t->position : other;
    const double *house = t->position[0] < other[0] ? other : t->position;
    test_assert(fabs(tower[0] - 0.105) < 0.001);
    test_assert(fabs(tower[1] - 1.67125) < 0.001);
    test_assert(fabs(tower[2] + 1.6175) < 0.001);
    test_assert(fabs(house[0] - 3.65) < 0.001);
    test_assert(fabs(house[1] - 2.29) < 0.001);
    test_assert(fabs(house[2] + 3.8075) < 0.001);
    ecs_fini(world);
}

static void pcg_edit(ecs_world_t *world, const char *code) {
    test_assert(ecs_script(world, {.code = code}) != 0);
    for (int i = 0; i < 4; i ++) {
        ecs_progress(world, 0.016f);
    }
}

void Pcg_editor_cursor(void) {
    ecs_world_t *world = pcg_editor_scene();
    ecs_entity_t camera = ecs_lookup(world, "camera");
    ecs_set(world, camera, Position, {15, 20, 32});
    ecs_set(world, camera, Rotation, {-0.78539816f, 0, 0});
    box_input_mouse_move(world, 0.5f, 0.5f, true);
    pcg_edit(world, "async { editor[Workbench].tool = tools.house }");
    test_int(box_input_cursor_get(world), CursorCrosshair);
    pcg_edit(world, "async { editor[Workbench].tool = tools.window }");
    test_int(box_input_cursor_get(world), CursorNotAllowed);
    pcg_edit(world, "async { const e = edit_create(tools.house, ground, {15, 0, 12})\n"
        " edit_select(0)\n editor[Workbench].tool = tools.select }");
    test_int(box_input_cursor_get(world), CursorPointer);
    box_input_key(world, KeyMouseLeft, true);
    for (int i = 0; i < 3; i ++) {
        ecs_progress(world, 0.016f);
    }
    test_int(box_input_cursor_get(world), CursorMove);
    box_input_key(world, KeyMouseLeft, false);
    pcg_edit(world, "async { editor[Workbench].tool = tools.door }");
    test_int(box_input_cursor_get(world), CursorCrosshair);
    ecs_fini(world);
}

void Pcg_editor_transforms(void) {
    ecs_world_t *world = pcg_editor_scene();
    pcg_edit(world, "async { const h = edit_create(tools.house, ground, {15, 0, 12}) }");
    pcg_edit(world, "async { adjust(tools.width, 1, true)\n"
        " edit_drag(editor[Workbench].selected, 0, {}, 1, -2, 0, 0)\n"
        " adjust(tools.rotate, 90, true) }");
    ecs_entity_t bay = ecs_lookup(world, "ground.village.placed.bay_0_1_0");
    test_flt(ecs_get(world, bay, Position)->x, 0.5f);
    const WorldTransform *t = ecs_get(world, bay, WorldTransform);
    test_assert(fabs(t->position[0] - 16.9125) < 0.001);
    test_assert(fabs(t->position[2] - 9.5) < 0.001);

    pcg_edit(world, "async { const t = edit_create(tools.tower, ground, {10, 0, 10}) }");
    pcg_edit(world, "async { adjust(tools.width, 3.3, true)\n"
        " edit_drag(editor[Workbench].selected, 0, {}, 1, 2, 0, 0)\n"
        " adjust(tools.rotate, 90, true) }");
    ecs_entity_t tower = ecs_lookup(world, "ground.village.placed_2");
    test_assert(tower != 0);
    const Shell *shell = ecs_get(world, tower, Shell);
    PcgFrame face = box_pcg_facade(&shell->footprint, true, 0, 0.1f, 0);
    bay = ecs_lookup_child(world, tower, "bay_0_0_0");
    t = ecs_get(world, bay, WorldTransform);
    test_assert(fabs(t->position[0] - 11 - face.position[2]) < 0.001);
    test_assert(fabs(t->position[2] - 12 + face.position[0]) < 0.001);

    pcg_edit(world, "async { const w = edit_create(tools.wall, ground, {1, 0, 10})\n"
        " edit_path(w, 1, {5, 0, 10}, 0) }");
    pcg_edit(world, "async { adjust(tools.width, 0.6, true)\n"
        " adjust(tools.height, 2, true)\n"
        " edit_drag(editor[Workbench].selected, 0, {}, 1, 2, 0, 0)\n"
        " adjust(tools.rotate, 90, true) }");
    ecs_entity_t run = ecs_lookup(world, "ground.village.placed_3.out_0000000000000001");
    test_assert(run != 0);
    const Sweep *sweep = ecs_get(world, run, Sweep);
    test_flt(sweep->scale[0], 0.6f);
    test_flt(sweep->scale[1], 2);
    t = ecs_get(world, run, WorldTransform);
    test_assert(fabs(t->position[0] - 12) < 0.001);
    test_assert(fabs(t->position[2] + 2) < 0.001);
    ecs_fini(world);
}

void Pcg_vegetation_impostors(void) {
    ecs_world_t *world = pcg_editor_scene();
    ecs_singleton_set(world, ImpostorBudget, {.frames = 64});
    pcg_edit(world, "async { edit_clear() }");
    pcg_edit(world,
        "ground { village { PlantingPlot field(kind: Vegetation, width: 10, depth: 8,"
        " seed: 140, falloff: 0) { box.transform.Position: {} } } }\n"
        "async { camera[box.camera.Camera].ortho_height = 45 }");
    ecs_entity_t plot = ecs_lookup(world, "ground.village.field");
    test_assert(plot != 0);
    int32_t count = ecs_get(world, plot, PcgStatus)->instances;
    test_assert(count > 0);

    box_render_draws_stats_t stats;
    for (int i = 0; i < 60; i ++) {
        ecs_progress(world, 0.016f);
        box_render_draws_stats(world, &stats);
        if (stats.impostors == count) {
            break;
        }
    }
    test_int(stats.impostors, count);
    test_assert(stats.impostor_batches < count);

    pcg_edit(world, "async { camera[box.camera.Camera].ortho_height = 6 }");
    box_render_draws_stats(world, &stats);
    test_int(stats.impostors, 0);
    test_int(ecs_get(world, plot, PcgStatus)->instances, count);

    pcg_edit(world, "async { camera[box.camera.Camera].ortho_height = 45 }");
    box_render_draws_stats(world, &stats);
    test_int(stats.impostors, count);
    ecs_fini(world);
}

void Pcg_mixed_plot_impostors(void) {
    ecs_world_t *world = pcg_editor_scene();
    ecs_singleton_set(world, ImpostorBudget, {.frames = 64});
    pcg_edit(world, "async { edit_clear() }");
    pcg_edit(world,
        "ground { village {\n"
        "  PlantingPlot wood(kind: Forest, seed: 501, falloff: 0)"
        " { box.transform.Position: {-12,0,0} }\n"
        "  PlantingPlot crops(kind: Farm, seed: 140, falloff: 0)"
        " { box.transform.Position: {} }\n"
        "  PlantingPlot garden(kind: Flowers, seed: 510, falloff: 0)"
        " { box.transform.Position: {12,0,0} }\n"
        "} }\n"
        "async { camera[box.camera.Camera].ortho_height = 21 }");

    const char *plots[] = {"ground.village.wood", "ground.village.crops", "ground.village.garden"};
    int32_t count = 0;
    for (int i = 0; i < 3; i ++) {
        ecs_entity_t plot = ecs_lookup(world, plots[i]);
        const PcgStatus *status = ecs_get(world, plot, PcgStatus);
        test_assert(status && status->instances > 0);
        count += status->instances;
    }

    box_render_draws_stats_t stats;
    for (int i = 0; i < 60; i ++) {
        ecs_progress(world, 0.016f);
        box_render_draws_stats(world, &stats);
        if (stats.impostors == count) {
            break;
        }
    }
    test_int(stats.impostors, count);
    pcg_edit(world, "async { camera[box.camera.Camera].ortho_height = 8 }");
    box_render_draws_stats(world, &stats);
    test_int(stats.impostors, 0);
    pcg_edit(world, "async { camera[box.camera.Camera].ortho_height = 46 }");
    box_render_draws_stats(world, &stats);
    test_int(stats.impostors, count);
    ecs_fini(world);
}

void Pcg_planting_overlap(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    ecs_singleton_get_mut(world, App)->headless = true;
    ecs_singleton_modified(world, App);
    char *path = box_app_locate("etc/scenes/pcg-medieval/cfg/common.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);

    test_int(ecs_script_run(world, "planting",
        "using box.transform\n"
        "ground { village { box.terrain.Rectangle: {size: {32,24}}\n"
        "  PlantingPlot heath(kind: Vegetation, width: 6, depth: 5, seed: 82, falloff: 0)"
        " { Position: {} }\n"
        "  PlantingPlot scrub(kind: Vegetation, width: 6, depth: 5, seed: 15)"
        " { Position: {} }\n"
        "  PlantingPlot woods(kind: Forest, width: 8, depth: 8, seed: 9)"
        " { Position: {11,0,0} }\n"
        "} }", NULL), 0);
    ecs_entity_t heath = ecs_lookup(world, "ground.village.heath");
    ecs_entity_t scrub = ecs_lookup(world, "ground.village.scrub");
    ecs_entity_t woods = ecs_lookup(world, "ground.village.woods");
    ecs_entity_t foxglove = ecs_lookup(world, "Foxglove");
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    int dense = ecs_get(world, heath, PcgStatus)->instances;
    test_assert(dense > 0);
    test_assert(ecs_get(world, scrub, PcgStatus)->instances > 0);
    test_int(ecs_count_id(world, foxglove), 0);

    test_assert(ecs_script(world, {.code =
        "async { ground.village.heath[PlantingPlot].falloff = 2.5 }"}) != 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    int feathered = ecs_get(world, heath, PcgStatus)->instances;
    test_assert(feathered > 0 && feathered < dense);

    ecs_set(world, woods, Position, {0, 0, 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_assert(ecs_count_id(world, foxglove) > 0);
    ecs_set(world, woods, Position, {11, 0, 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, foxglove), 0);
    test_int(ecs_get(world, heath, PcgStatus)->instances, feathered);
    ecs_fini(world);
}

void Pcg_moving_hidden_placement(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t obstacle = ecs_new(world);
    ecs_set(world, obstacle, Box, {2, 2, 2});
    ecs_set(world, obstacle, Position, {0});
    ecs_entity_t item = ecs_new(world);
    ecs_set(world, item, PcgClear, {.types = {ecs_id(Box)}});
    ecs_set(world, item, Position, {0});
    for (int i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }
    test_assert(ecs_has_id(world, item, EcsDisabled));
    ecs_set(world, item, Position, {3, 0, 0});
    ecs_progress(world, 0);
    test_assert(!ecs_has_id(world, item, EcsDisabled));
    ecs_fini(world);
}

void Pcg_elliptical_cut_footprint(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "cut", "using box.geometry\nusing box.transform\n"
        "target { Position: {}; Box: {6, 4, 6}\n"
        "  cutter { Position: {}; Shell: {round: true, height: 2, "
        "footprint: [{-2,-1},{2,-1},{2,1},{-2,1}]}; Cutout: {mode: CutSolid} }\n}\n",
        NULL), 0);
    for (int i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
    }
    uint32_t offset = ecs_get(world, ecs_lookup(world, "target"), ShapeMesh)->cuts;
    test_assert(box_cut_contains(world, offset, (vec3){1.2f, 1, 0.5f}));
    test_assert(!box_cut_contains(world, offset, (vec3){1.8f, 1, 0.8f}));
    ecs_fini(world);
}

void Pcg_rotated_claims(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t group = ecs_new(world);
    ecs_entity_t occupied = ecs_lookup_symbol(world, "PcgOccupied", false, false);
    test_assert(occupied != 0);
    ecs_entity_t across = ecs_new(world), along = ecs_new(world);
    ecs_set(world, across, Rotation, {0, GLM_PI_2f, 0});
    ecs_set(world, across, PcgClaim, {.size = {4, 1, 0.2f}, .group = group, .priority = 2});
    ecs_set(world, along, Position, {2.6f, 0, 0});
    ecs_set(world, along, PcgClaim, {.size = {4, 1, 0.2f}, .group = group, .priority = 1});
    ecs_progress(world, 0);
    test_assert(ecs_has_id(world, across, occupied));
    test_assert(ecs_has_id(world, along, occupied));
    ecs_set(world, along, Position, {0, 0, 1.2f});
    ecs_progress(world, 0);
    test_assert(!ecs_has_id(world, along, occupied));
    ecs_fini(world);
}

void Pcg_independent_contact_rules(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_templates.flecs");
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    test_int(ecs_script_run(world, "contacts",
        "using box.world\n"
        "template Mount : pcg.Crossing {}\n"
        "template Margin : pcg.Crossing {}\n"
        "Assembly { mount { pcg.Contact: {from: Track, to: Segment, meet: 1, emit: Mount} }\n"
        "bank { pcg.Contact: {from: Panel, to: Track, meet: 32, reach: 2, reach_width: 0.5, emit: Margin} } }",
        NULL), 0);
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, ecs_lookup(world, "Marker")), 1);
    test_int(ecs_count_id(world, ecs_lookup(world, "Mount")), 1);
    ecs_entity_t margin = ecs_lookup(world, "Margin");
    test_int(ecs_count_id(world, margin), 1);
    ecs_iter_t it = ecs_each_id(world, margin);
    test_assert(ecs_each_next(&it));
    const PcgCrossing *near = ecs_get_id(world, it.entities[0], margin);
    test_flt(near->gap, 3);
    test_flt(near->other_station, 8);
    ecs_iter_fini(&it);
    ecs_set(world, ecs_lookup(world, "sheet.panel"), Position, {30, 0, 0});
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, margin), 0);
    ecs_fini(world);
}

void Pcg_plot_preview(void) {
    ecs_world_t *world = pcg_editor_scene();
    ecs_entity_t camera = ecs_lookup(world, "camera");
    ecs_entity_t view = ecs_lookup(world, "view");
    ecs_set(world, camera, Position, {15, 20, 32});
    ecs_set(world, camera, Rotation, {-0.78539816f, 0, 0});
    box_input_mouse_move(world, 0.5f, 0.5f, true);
    pcg_edit(world, "async { editor[Workbench].tool = tools.forest }");
    ecs_entity_t plot = ecs_lookup(world, "ground.village.placed");
    test_assert(plot != 0);
    test_assert(ecs_has_id(world, plot, ecs_lookup(world, "PlantingPlot")));
    test_assert(!ecs_has(world, plot, Opacity));
    const ViewOutline *outline = ecs_get(world, view, ViewOutline);
    test_int(ecs_vec_count(&outline->entities), 0);
    test_int(outline->active, 0);
    test_assert(ecs_has(world, ecs_lookup(world, "guides.plot_outline"), Path3D));
    pcg_edit(world, "async { editor[Workbench].tool = tools.house }");
    outline = ecs_get(world, view, ViewOutline);
    test_int(ecs_vec_count(&outline->entities), 1);
    test_assert(ecs_has(world, outline->active, Shell));
    ecs_fini(world);
}

void Pcg_editor_modes_and_edges(void) {
    ecs_world_t *world = pcg_editor_scene();
    pcg_edit(world, "async { edit_clear() }");
    pcg_edit(world, "async { edit_button(tools.move)\n"
        " const h = edit_create(tools.house, ground, {0, 0, 0}) }");
    ecs_entity_t house = ecs_lookup(world, "ground.village.placed");
    test_assert(ecs_lookup(world, "guides.gizmo.axis_0") != 0);
    pcg_edit(world, "async { edit_drag(editor[Workbench].selected, 0, {}, 90, 0, 0, 0)\n"
        " edit_button(tools.turn) }");
    test_assert(ecs_lookup(world, "guides.gizmo.ring") != 0);
    test_assert(ecs_lookup(world, "guides.gizmo.axis_0") == 0);
    test_assert(fabs(ecs_get(world, house, Position)->x - 19.545) < 0.001);
    pcg_edit(world, "async { edit_button(tools.scale) }");
    test_assert(ecs_has(world, ecs_lookup(world, "guides.gizmo.axis_0.tip"), Box));
    pcg_edit(world, "async { edit_button(tools.select) }");
    test_assert(ecs_lookup(world, "guides.gizmo.axis_0") == 0);
    pcg_edit(world, "async { const r = edit_create(tools.path, ground, {-1, 0, 4})\n"
        " edit_path(r, 1, {2, 0, 4}, 0)\n editor[Workbench].point = 1\n"
        " edit_drag(r, -1, {90, 0, 4}, 0, 0, 0, 0) }");
    ecs_entity_t road = ecs_lookup(world, "ground.village.placed_2");
    const Path3D *path = ecs_get(world, road, Path3D);
    test_flt(path->start[0], -1);
    test_flt(ecs_vec_first_t(&path->segments, PathSegment3D)->end[0], 21.375f);
    test_flt(ecs_get(world, road, Position)->x, 0);
    pcg_edit(world, "async { edit_button(tools.move)\n"
        " edit_drag(editor[Workbench].selected, 0, {}, 3, 20, 0, 0) }");
    path = ecs_get(world, road, Path3D);
    test_flt(path->start[0], -1);
    test_flt(path->start[2], 15.375f);
    test_flt(ecs_vec_first_t(&path->segments, PathSegment3D)->end[2], 15.375f);
    ecs_fini(world);
}

void Pcg_subtract_plot(void) {
    ecs_world_t *world = pcg_editor_scene();
    pcg_edit(world, "async { edit_clear() }");
    pcg_edit(world, "ground { village {\n"
        " PlantingPlot garden(kind: Flowers, width: 5, depth: 4, falloff: 0, seed: 91)"
        " { box.transform.Position: {} }\n"
        " PlantingPlot field(kind: Farm, width: 5, depth: 4, falloff: 0, seed: 13)"
        " { box.transform.Position: {} }\n} }");
    ecs_entity_t garden = ecs_lookup(world, "ground.village.garden");
    ecs_entity_t field = ecs_lookup(world, "ground.village.field");
    int32_t flowers = ecs_get(world, garden, PcgStatus)->instances;
    int32_t crops = ecs_get(world, field, PcgStatus)->instances;
    test_assert(flowers > 0 && crops > 0);
    pcg_edit(world, "async { const m = edit_create(tools.subtract, ground, {})\n"
        " adjust(tools.width, 52, true)\n adjust(tools.depth, 41, true)\n"
        " toggle_plot(m, \"field\") }");
    ecs_entity_t mask = ecs_lookup(world, "ground.village.placed");
    test_flt(ecs_get(world, mask, Ellipse)->radius[0], 26);
    test_flt(ecs_get(world, mask, Ellipse)->radius[1], 20.5f);
    test_int(ecs_get(world, garden, PcgStatus)->instances, 0);
    test_int(ecs_get(world, field, PcgStatus)->instances, crops);
    pcg_edit(world, "async { toggle_plot(ground.village.placed, \"field\") }");
    test_int(ecs_get(world, field, PcgStatus)->instances, 0);
    pcg_edit(world, "async { edit_button(tools.species.MeadowDaisy) }");
    int32_t daisies = ecs_get(world, garden, PcgStatus)->instances;
    test_assert(daisies > 0 && daisies < flowers);
    pcg_edit(world, "async { edit_remove(ground.village.placed) }");
    test_int(ecs_get(world, garden, PcgStatus)->instances, flowers);
    test_int(ecs_get(world, field, PcgStatus)->instances, crops);
    pcg_edit(world, "async { edit_history(true) }");
    test_int(ecs_get(world, garden, PcgStatus)->instances, daisies);
    ecs_fini(world);
}

void Pcg_fence_gate_and_bridge(void) {
    ecs_world_t *world = pcg_editor_scene();
    pcg_edit(world, "async { edit_clear() }");
    pcg_edit(world, "using box.geometry\nground { village {\n"
        " Road street(width: 2) { Path3D: {start: {-8,0,0}, segments: [{kind: Line, end: {8,0,0}}]} }\n"
        " River brook(width: 3) { Path3D: {start: {4,0,-6}, segments: [{kind: Line, end: {4,0,6}}]} }\n"
        " Fence hedge(width: 0.2) { Path3D: {start: {-4,0,-6}, segments: [{kind: Line, end: {-4,0,6}}]} }\n"
        "} }");
    ecs_entity_t leaves = ecs_lookup(world, "GateLeaves");
    ecs_entity_t bridge = ecs_lookup(world, "StoneBridge");
    test_int(ecs_count_id(world, leaves), 0);
    test_int(ecs_count_id(world, bridge), 0);
    pcg_edit(world, "async { const gate = edit_create(tools.door, ground, {-4,0,0}) }");
    test_int(ecs_count_id(world, leaves), 1);
    pcg_edit(world, "async { edit_history(true) }");
    test_int(ecs_count_id(world, leaves), 0);
    pcg_edit(world, "async { edit_history(false) }");
    test_int(ecs_count_id(world, leaves), 1);
    pcg_edit(world, "async { edit_select(ground.village.street)\n edit_choice(tools.paving, 1) }");
    test_int(ecs_count_id(world, bridge), 1);
    pcg_edit(world, "async { edit_choice(tools.paving, 2) }");
    test_int(ecs_count_id(world, bridge), 1);
    pcg_edit(world, "async { edit_choice(tools.paving, 0) }");
    test_int(ecs_count_id(world, bridge), 0);
    ecs_fini(world);
}

void Pcg_bridge_at_sample_boundary(void) {
    ecs_world_t *world = pcg_editor_scene();
    pcg_edit(world, "async { edit_clear() }");
    pcg_edit(world, "using box.geometry\nground { village {\n"
        " River stream(width: 3.4) { Path3D: {start: {-1,0,-8}, segments: [{kind: Line, end: {1,0,8}}]} }\n"
        " Road lane(width: 1.5) { Path3D: {start: {-9,0,0}, segments: [{kind: Line, end: {9,0,0}}]} }\n"
        "} }");
    ecs_entity_t crossing = ecs_lookup(world, "StreamCrossing");
    test_int(ecs_count_id(world, crossing), 1);
    ecs_iter_t it = ecs_each_id(world, crossing);
    test_assert(ecs_each_next(&it));
    const PcgCrossing *c = ecs_get_id(world, it.entities[0], crossing);
    test_assert(fabsf(c->station - 9) < 0.001f);
    ecs_iter_fini(&it);
    ecs_fini(world);
}

void Pcg_fence_contacts(void) {
    ecs_world_t *world = pcg_editor_scene();
    pcg_edit(world, "async { edit_clear() }");
    pcg_edit(world, "using box.geometry\nground { village {\n"
        " Fence rail(width: 0.22) { Path3D: {start: {-6,0,0}, segments: [{kind: Line, end: {6,0,0}}]} }\n"
        " Fence branch(width: 0.22) { Path3D: {start: {-3,0,-3}, segments: [{kind: Line, end: {-3,0,3}}]} }\n"
        " Rampart wall(width: 0.59, height: 0.8) { Path3D: {start: {0,0,-3}, segments: [{kind: Line, end: {0,0,3}}]} }\n"
        " River brook(width: 1.9) { Path3D: {start: {3,0,-6}, segments: [{kind: Line, end: {3,0,6}}]} }\n"
        "} }");
    ecs_entity_t ends = ecs_lookup(world, "FenceEnd");
    test_int(ecs_count_id(world, ends), 5);
    test_int(ecs_count_id(world, ecs_lookup(world, "GateSocket")), 0);
    ecs_set(world, ecs_lookup(world, "ground.village.rail"), Position, {0, 0, 9});
    ecs_progress(world, 0.016f);
    test_int(ecs_count_id(world, ends), 0);
    ecs_fini(world);
}

void Pcg_editor_gable_finish(void) {
    ecs_world_t *world = pcg_editor_scene();
    pcg_edit(world, "async { edit_clear() }");
    pcg_edit(world, "async { const h = edit_create(tools.house, ground, {})\n"
        " edit_button(tools.roof)\n adjust(tools.pitch, 2.2, true) }");
    ecs_entity_t house = ecs_lookup(world, "ground.village.placed");
    test_assert(ecs_lookup(world, "ground.village.placed.framing_1.weatherboard_11") != 0);
    pcg_edit(world, "async { edit_button(tools.material)\n edit_choice(tools.wallFinish, 4) }");
    test_int(ecs_get(world, house, Courses)->pattern, CoursesBrick);
    const box_mesh_t *mesh = box_mesh_cache_get(box_mesh_cache_of(world),
        ecs_get(world, house, ShapeMesh)->mesh);
    const Shell *shell = ecs_get(world, house, Shell);
    bool left = false, right = false;
    for (int32_t i = 0; i < mesh->vertex_count; i ++) {
        const float *p = mesh->vertices[i].position;
        if (p[1] > shell->height + 0.5f) {
            left |= p[0] < -2.13f;
            right |= p[0] > 2.13f;
        }
    }
    test_assert(left && right);
    pcg_edit(world, "async { edit_choice(tools.wallFinish, 1)\n"
        " edit_button(tools.decorations)\n edit_choice(tools.bayStyle, 3) }");
    test_assert(!ecs_has(world, house, Courses));
    test_assert(ecs_has(world, house, PbrTextures));
    ecs_fini(world);
}

void Pcg_cutout_hierarchy(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t parent = ecs_new(world);
    ecs_set(world, parent, Position, {0, 0, 0});
    ecs_entity_t root = ecs_new_w_pair(world, EcsChildOf, parent);
    ecs_set(world, root, Position, {0, 0, 0});
    ecs_entity_t child = ecs_new_w_pair(world, EcsChildOf, root);
    ecs_set(world, child, Position, {0, 0, 0});
    ecs_set(world, child, Box, {4, 4, 4});
    ecs_entity_t source = ecs_new(world);
    ecs_set(world, source, Position, {0, 0, 0});
    ecs_set(world, source, Box, {1, 1, 1});
    ecs_set(world, source, Cutout, {.target = root});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    uint32_t at = ecs_get(world, child, ShapeMesh)->cuts;
    test_assert(at != 0);
    ecs_set(world, parent, Position, {8, 0, 0});
    ecs_progress(world, 0);
    test_int(ecs_get(world, child, ShapeMesh)->cuts, 0);
    ecs_set(world, source, Position, {8, 0, 0});
    ecs_progress(world, 0);
    at = ecs_get(world, child, ShapeMesh)->cuts;
    test_assert(at != 0);
    test_assert(box_cut_contains(world, at, (vec3){8, 0, 0}));
    ecs_entity_t extra = ecs_new_w_pair(world, EcsChildOf, root);
    ecs_set(world, extra, Box, {1, 1, 1});
    ecs_set(world, extra, Position, {0, 0, 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_assert(ecs_get(world, extra, ShapeMesh)->cuts != 0);
    test_uint(ecs_get(world, child, ShapeMesh)->cuts, at);
    ecs_remove_pair(world, extra, EcsChildOf, root);
    ecs_progress(world, 0);
    test_int(ecs_get(world, extra, ShapeMesh)->cuts, 0);
    ecs_delete(world, root);
    ecs_progress(world, 0);
    ecs_fini(world);
}

static ecs_entity_t pcg_first_instance(ecs_world_t *world, const char *name) {
    ecs_iter_t it = ecs_each_id(world, ecs_lookup(world, name));
    test_assert(ecs_each_next(&it));
    ecs_entity_t result = it.entities[0];
    ecs_iter_fini(&it);
    return result;
}

void Pcg_local_model_edits(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_templates.flecs");
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    for (int i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }
    ecs_entity_t marker = pcg_first_instance(world, "Marker");
    ecs_entity_t pad = pcg_first_instance(world, "Pad");
    ecs_entity_t bar = ecs_lookup(world, "sheet.bar");
    ecs_entity_t panel = ecs_lookup(world, "sheet.panel");
    ecs_set(world, marker, Position, {77, 0, 0});
    ecs_set(world, pad, Position, {22, 0, 0});
    ecs_set(world, ecs_lookup(world, "sheet.low"), Position, {6, 0, 0});
    ecs_progress(world, 0);
    test_flt(ecs_get(world, marker, Position)->x, 77);
    test_flt(ecs_get(world, pad, Position)->x, 22);
    ecs_set(world, bar, Position, {1, 0, 0});
    ecs_progress(world, 0);
    test_flt(ecs_get(world, marker, Position)->x, 1);
    test_flt(ecs_get(world, pad, Position)->x, 22);
    ecs_set(world, panel, Position, {12, 0, 0});
    ecs_progress(world, 0);
    test_flt(ecs_get(world, pad, Position)->x, 0);
    ecs_delete(world, bar);
    ecs_progress(world, 0);
    test_assert(!ecs_is_alive(world, marker));
    test_assert(ecs_is_alive(world, pad));
    ecs_remove(world, ecs_lookup(world, "sheet.panel.pad"), PcgSocketFrame);
    ecs_progress(world, 0);
    test_assert(!ecs_is_alive(world, pad));
    ecs_fini(world);
}

void Pcg_claim_propagation(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t occupied = ecs_lookup_symbol(world, "PcgOccupied", false, false);
    ecs_entity_t group = ecs_new(world), parent = ecs_new(world), e[8];
    for (int i = 0; i < 8; i ++) {
        e[i] = i ? ecs_new(world) : ecs_new_w_pair(world, EcsChildOf, parent);
        ecs_set(world, e[i], Position, {i * 1.5f, 0, 0});
        ecs_set(world, e[i], PcgClaim, {.size = {2, 1, 1}, .group = group, .priority = 9 - i});
    }
    ecs_progress(world, 0);
    for (int i = 0; i < 8; i ++) {
        test_bool(ecs_has_id(world, e[i], occupied), i % 2 == 0);
    }
    ecs_set(world, parent, Position, {30, 0, 0});
    ecs_progress(world, 0);
    for (int i = 1; i < 8; i ++) {
        test_bool(ecs_has_id(world, e[i], occupied), i % 2 == 1);
    }
    ecs_set(world, parent, Position, {0, 0, 0});
    ecs_progress(world, 0);
    for (int i = 0; i < 8; i ++) {
        test_bool(ecs_has_id(world, e[i], occupied), i % 2 == 0);
    }
    ecs_delete(world, parent);
    ecs_progress(world, 0);
    for (int i = 1; i < 8; i ++) {
        test_bool(ecs_has_id(world, e[i], occupied), i % 2 == 1);
    }
    ecs_fini(world);
}

void Pcg_claim_merge_replay(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "merge",
        "using box.world\nusing box.transform\n"
        "Group {}\ntemplate Span : pcg.Claimed {}\n"
        "a { pcg.Claim: {group: Group, size: {2, 1, 1}, priority: 3, merge: 0.2, emit: Span} }\n"
        "b { Position: {1.5,0,0}; pcg.Claim: {group: Group, size: {2,1,1}, priority: 2, merge: 0.2} }\n"
        "c { Position: {3,0,0}; pcg.Claim: {group: Group, size: {2,1,1}, priority: 1} }\n"
        "far { Position: {50,0,0}; pcg.Claim: {group: Group, size: {2,1,1}} }", NULL), 0);
    ecs_entity_t occupied = ecs_lookup_symbol(world, "PcgOccupied", false, false);
    ecs_entity_t type = ecs_lookup(world, "Span"), c = ecs_lookup(world, "c");
    ecs_progress(world, 0);
    ecs_entity_t span = pcg_first_instance(world, "Span");
    test_flt(((const PcgClaimed*)ecs_get_id(world, span, type))->width, 3.5);
    test_assert(!ecs_has_id(world, c, occupied));
    ecs_set(world, span, Position, {20, 0, 0});
    ecs_set(world, ecs_lookup(world, "far"), Position, {60, 0, 0});
    ecs_progress(world, 0);
    test_flt(ecs_get(world, span, Position)->x, 20);
    test_assert(!ecs_has_id(world, c, occupied));
    ecs_delete(world, ecs_lookup(world, "b"));
    ecs_progress(world, 0);
    test_flt(((const PcgClaimed*)ecs_get_id(world, span, type))->width, 2);
    test_assert(ecs_has_id(world, c, occupied));
    ecs_fini(world);
}

void Pcg_local_link_pairing(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "pairing",
        "using box.world\nusing box.transform\n"
        "Port {}\ntemplate Cable : pcg.Span {}\n"
        "pcg.Rule Lines { pcg.Link: {kind: Port, length: {0,5}, facing: 0.8, emit: Cable} }\n"
        "area { pcg.Area: {rule: Lines}\n"
        " a { Position: {0,2,0}; pcg.SocketFrame: {kind: Port} }\n"
        " b { Position: {0,2,2}; pcg.SocketFrame: {kind: Port} }\n"
        " c { Position: {0,2,4}; Rotation: {0,3.14159265,0}; pcg.SocketFrame: {kind: Port} }\n"
        " far { Position: {22,2,0}; pcg.SocketFrame: {kind: Port} }\n}", NULL), 0);
    for (int i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
    }
    ecs_entity_t cable = pcg_first_instance(world, "Cable");
    ecs_entity_t type = ecs_lookup(world, "Cable");
    ecs_set(world, cable, Position, {11,0,0});
    ecs_set(world, ecs_lookup(world, "area.far"), Position, {30,2,0});
    ecs_progress(world, 0);
    test_flt(ecs_get(world, cable, Position)->x, 11);
    ecs_set(world, ecs_lookup(world, "area.b"), Position, {20,2,0});
    ecs_progress(world, 0);
    test_assert(!ecs_is_alive(world, cable));
    test_int(ecs_count_id(world, type), 1);
    ecs_entity_t next = pcg_first_instance(world, "Cable");
    test_flt(((const PcgSpan*)ecs_get_id(world, next, type))->length, 4);
    ecs_delete(world, ecs_lookup(world, "area.c"));
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, type), 0);
    ecs_fini(world);
}

void Pcg_link_parent_move(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "link_parent",
        "using box.world\nusing box.transform\n"
        "Port {}\ntemplate Cable : pcg.Span {}\n"
        "pcg.Rule Lines { pcg.Link: {kind: Port, length: {0,5}, facing: 0.8, emit: Cable} }\n"
        "area { pcg.Area: {rule: Lines}\n"
        " a { Position: {0,2,0}; pcg.SocketFrame: {kind: Port} }\n"
        " branch { Position: {0,0,0}\n"
        "  b { Position: {0,2,3}; Rotation: {0,3.14159265,0}; pcg.SocketFrame: {kind: Port} }\n"
        " }\n}", NULL), 0);
    ecs_entity_t type = ecs_lookup(world, "Cable");
    ecs_entity_t parent = ecs_lookup(world, "area.branch");
    const float offsets[] = {0, 1, 4, -1};
    for (int i = 0; i < 4; i ++) {
        ecs_set(world, parent, Position, {0,0,offsets[i]});
        ecs_progress(world, 0);
        float length = 3 + offsets[i];
        test_int(ecs_count_id(world, type), length <= 5 ? 1 : 0);
        if (length <= 5) {
            ecs_entity_t cable = pcg_first_instance(world, "Cable");
            test_flt(((const PcgSpan*)ecs_get_id(world, cable, type))->length, length);
        }
    }
    ecs_fini(world);
}

void Pcg_link_obstacle_move(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "obstacle",
        "using box.world\nusing box.transform\n"
        "Port {}\nBlocker {}\ntemplate Cable : pcg.Span {}\n"
        "pcg.Rule Lines { pcg.Link: {kind: Port, length: {0, 5}, facing: 0.8, "
        "avoid: [Blocker], emit: Cable} }\n"
        "area { pcg.Area: {rule: Lines}\n"
        " a { Position: {0, 2, 0}; pcg.SocketFrame: {kind: Port} }\n"
        " b { Position: {0, 2, 4}; Rotation: {0, 3.14159265, 0}; "
        "pcg.SocketFrame: {kind: Port} }\n}\n"
        "obstacle { Blocker; Position: {3, 2, 2} }", NULL), 0);
    ecs_entity_t blocker = ecs_lookup(world, "obstacle");
    ecs_set(world, blocker, Box, {1, 2, 1});
    ecs_entity_t type = ecs_lookup(world, "Cable");
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, type), 1);
    ecs_entity_t cable = pcg_first_instance(world, "Cable");
    ecs_set(world, cable, Position, {0.1, 0, 0});
    ecs_set(world, blocker, Position, {2, 2, 2});
    ecs_progress(world, 0);
    test_flt(ecs_get(world, cable, Position)->x, 0.1);
    ecs_set(world, blocker, Position, {0, 2, 2});
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, type), 0);
    ecs_set(world, blocker, Position, {-2, 2, 2});
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, type), 1);
    test_assert(!ecs_is_alive(world, cable));
    ecs_fini(world);
}

void Pcg_incremental_claim_equivalence(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t occupied = ecs_lookup_symbol(world, "PcgOccupied", false, false);
    const ecs_type_info_t *info = ecs_get_type_info(world, occupied);
    ecs_entity_t group = ecs_new(world), refresh = ecs_new(world);
    ecs_set(world, refresh, PcgAt, {0});
    enum { Count = 48 };
    ecs_entity_t ids[Count];
    void *saved[Count];
    for (int i = 0; i < Count; i ++) {
        ids[i] = ecs_new(world);
        ecs_set(world, ids[i], Position, {i % 12, 0, i / 12});
        ecs_set(world, ids[i], PcgClaim, {.group = group, .size = {1.3f, 1, 1.1f},
            .priority = i % 5, .slide = i % 3 * 0.15f, .merge = i % 2 * 0.2f,
            .grow = i % 5 == 0 ? 0.1f : 0, .snap = i % 7 == 0 ? 0.35f : 0});
        saved[i] = ecs_os_malloc(info->size);
    }
    ecs_progress(world, 0);
    for (int step = 0; step < 96; step ++) {
        int k = step * 17 % Count;
        if (!(step % 11)) {
            ecs_remove(world, ids[k], PcgClaim);
        } else if (!(step % 4)) {
            ecs_set(world, ids[k], PcgClaim, {.group = group, .priority = step % 7,
                .size = {0.7f + 0.1f * (step % 15), 1, 1.6f}, .merge = 0.3f});
        } else {
            ecs_set(world, ids[k], Position, {(step * 31 % 65) * 0.2f, 0, step % 4});
            ecs_set(world, ids[k], Rotation, {0, step % 3 * 0.41f, 0});
        }
        ecs_progress(world, 0);
        bool present[Count];
        for (int i = 0; i < Count; i ++) {
            const void *data = ecs_get_id(world, ids[i], occupied);
            present[i] = data != NULL;
            if (data) {
                memcpy(saved[i], data, info->size);
            }
        }
        ecs_modified(world, refresh, PcgAt);
        ecs_progress(world, 0);
        for (int i = 0; i < Count; i ++) {
            const void *data = ecs_get_id(world, ids[i], occupied);
            test_bool(data != NULL, present[i]);
            if (data) {
                test_int(memcmp(saved[i], data, info->size), 0);
            }
        }
    }
    for (int i = 0; i < Count; i ++) {
        ecs_os_free(saved[i]);
    }
    ecs_fini(world);
}

void Pcg_reparent_and_retag(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ECS_TAG(world, Blocker);
    ecs_entity_t a = ecs_new(world), b = ecs_new(world);
    ecs_set(world, b, Position, {10, 0, 0});
    ecs_entity_t group = ecs_new_w_pair(world, EcsChildOf, a);
    ecs_entity_t obstacle = ecs_new_w_pair(world, EcsChildOf, group);
    ecs_set(world, obstacle, Box, {2, 2, 2});
    ecs_add(world, obstacle, Blocker);
    ecs_entity_t item = ecs_new(world);
    ecs_set(world, item, PcgClear, {.types = {Blocker}});
    ecs_progress(world, 0);
    test_assert(ecs_has_id(world, item, EcsDisabled));
    ecs_add_pair(world, group, EcsChildOf, b);
    ecs_progress(world, 0);
    test_assert(!ecs_has_id(world, item, EcsDisabled));
    ecs_set(world, b, Position, {0, 0, 0});
    ecs_progress(world, 0);
    test_assert(ecs_has_id(world, item, EcsDisabled));
    ecs_progress(world, 0);
    ecs_remove(world, obstacle, Blocker);
    ecs_progress(world, 0);
    test_assert(!ecs_has_id(world, item, EcsDisabled));
    ecs_add(world, obstacle, Blocker);
    ecs_progress(world, 0);
    test_assert(ecs_has_id(world, item, EcsDisabled));
    ecs_delete(world, group);
    ecs_progress(world, 0);
    test_assert(!ecs_has_id(world, item, EcsDisabled));
    ecs_fini(world);
}

void Pcg_crossing_water_changes(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_templates.flecs");
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    for (int i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }
    ecs_entity_t marker = pcg_first_instance(world, "Marker");
    ecs_entity_t type = ecs_lookup(world, "Marker");
    ecs_entity_t lake = ecs_new(world), shape = ecs_new(world);
    ecs_set(world, shape, Rectangle, {.size = {4, 4}});
    ecs_set(world, lake, TerrainWater, {.shape = shape, .height = 2});
    ecs_progress(world, 0);
    test_flt(((const PcgCrossing*)ecs_get_id(world, marker, type))->water, 2);
    ecs_set(world, shape, Position, {10, 0, 0});
    ecs_progress(world, 0);
    test_flt(((const PcgCrossing*)ecs_get_id(world, marker, type))->water, 0);
    ecs_remove(world, shape, Position);
    ecs_progress(world, 0);
    test_flt(((const PcgCrossing*)ecs_get_id(world, marker, type))->water, 2);
    ecs_delete(world, lake);
    ecs_progress(world, 0);
    test_flt(((const PcgCrossing*)ecs_get_id(world, marker, type))->water, 0);
    ecs_fini(world);
}

void Pcg_nested_clear_changes(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t obstacle = ecs_new(world);
    ecs_set(world, obstacle, Box, {4, 2, 4});
    ecs_entity_t outer = ecs_new(world);
    ecs_set(world, outer, PcgClear, {.types = {ecs_id(Box)}});
    ecs_entity_t inner = ecs_new_w_pair(world, EcsChildOf, outer);
    ecs_set(world, inner, PcgClear, {.types = {ecs_id(Box)}});
    ecs_entity_t off = ecs_new_w_pair(world, EcsChildOf, inner);
    ecs_add_id(world, off, EcsDisabled);
    for (int i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
    }
    ecs_entity_t child = ecs_new_w_pair(world, EcsChildOf, inner);
    ecs_progress(world, 0);
    test_assert(ecs_has_id(world, child, EcsDisabled));
    ecs_remove(world, outer, PcgClear);
    ecs_progress(world, 0);
    test_assert(!ecs_has_id(world, outer, EcsDisabled));
    test_assert(ecs_has_id(world, child, EcsDisabled));
    ecs_add_pair(world, child, EcsChildOf, outer);
    ecs_progress(world, 0);
    test_assert(!ecs_has_id(world, child, EcsDisabled));
    ecs_delete(world, obstacle);
    ecs_progress(world, 0);
    test_assert(!ecs_has_id(world, inner, EcsDisabled));
    test_assert(ecs_has_id(world, off, EcsDisabled));
    ecs_fini(world);
}

void Pcg_divide_long_rotated_path(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "long",
        "using box.world\nusing box.geometry\nusing box.transform\n"
        "template LineBand : pcg.Span {}\n"
        "template Pillar : pcg.Socket {}\n"
        "pcg.Rule Repeat { pcg.Along: {mode: AlongDivide, spacing: 1,"
        " items: [{Pillar, 0, 1}]} }\n"
        "block { Position: {-35, 0, 5}; Rotation: {0, 1.5707963, 0}\n"
        " LineBand band(width: 1) {\n"
        "  Path3D: {start: {-64, 0, 0}, segments: [{kind: Line, end: {-32, 0, 0}},"
        " {kind: Line, end: {0, 0, 0}}, {kind: Line, end: {32, 0, 0}},"
        " {kind: Line, end: {64, 0, 0}}]}\n"
        "  pcg.Area: {rule: Repeat}\n }\n}\n", NULL), 0);
    for (int i = 0; i < 16; i ++) {
        ecs_progress(world, 0);
    }
    ecs_entity_t pillar = ecs_lookup(world, "Pillar");
    test_int(ecs_count_id(world, pillar), 129);
    bool seen[129] = {0};
    ecs_iter_t it = ecs_each_id(world, pillar);
    while (ecs_each_next(&it)) {
        for (int i = 0; i < it.count; i ++) {
            const Position *p = ecs_get(world, it.entities[i], Position);
            const PcgSocket *socket = ecs_get_id(world, it.entities[i], pillar);
            test_assert(socket->index >= 0 && socket->index <= 128);
            test_assert(!seen[socket->index]);
            seen[socket->index] = true;
            test_assert(fabs(p->x - (socket->index - 64)) < 0.001);
            test_assert(fabs(p->z) < 0.001);
        }
    }
    ecs_fini(world);
}

void Pcg_divide_within_mask(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "clip",
        "using box.world\nusing box.geometry\nusing box.transform\n"
        "template Band : pcg.Span {}\n"
        "template Pillar : pcg.Socket {}\n"
        "clip { Position: {-13, 0, 0}; box.terrain.Rectangle: {size: {8.2, 8}} }\n"
        "pcg.Rule Repeat { pcg.Along: {mode: AlongDivide, spacing: 1,"
        " items: [{Pillar, 0, 1}]}\n pcg.When: {within: clip}\n }\n"
        "Band band(width: 1) {\n"
        " Path3D: {start: {-80, 0, 0}, segments: [{kind: Line, end: {-40, 0, 0}},"
        " {kind: Line, end: {0, 0, 0}}, {kind: Line, end: {40, 0, 0}},"
        " {kind: Line, end: {80, 0, 0}}]}\n"
        " pcg.Area: {rule: Repeat}\n}\n", NULL), 0);
    for (int i = 0; i < 16; i ++) {
        ecs_progress(world, 0);
    }
    ecs_entity_t pillar = ecs_lookup(world, "Pillar");
    test_int(ecs_count_id(world, pillar), 9);
    bool seen[9] = {0};
    ecs_iter_t it = ecs_each_id(world, pillar);
    while (ecs_each_next(&it)) {
        for (int i = 0; i < it.count; i ++) {
            const PcgSocket *socket = ecs_get_id(world, it.entities[i], pillar);
            const Position *p = ecs_get(world, it.entities[i], Position);
            int slot = socket->index - 63;
            test_assert(slot >= 0 && slot < 9);
            test_assert(!seen[slot]);
            seen[slot] = true;
            test_assert(fabs(p->x - (slot - 17)) < 0.001);
        }
    }
    ecs_fini(world);
}

void Pcg_divide_closed_mask(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "closed",
        "using box.world\nusing box.geometry\n"
        "template Band : pcg.Span {}\n"
        "template Pillar : pcg.Socket {}\n"
        "clip { box.terrain.Rectangle: {size: {8.2, 90}} }\n"
        "pcg.Rule Repeat { pcg.Along: {mode: AlongDivide, spacing: 1,"
        " items: [{Pillar, 0, 1}]}\n pcg.When: {within: clip}\n }\n"
        "Band band(width: 1) {\n"
        " Path3D: {closed: true, start: {0, 0, -40}, segments: ["
        " {kind: Line, end: {40, 0, -40}}, {kind: Line, end: {40, 0, 40}},"
        " {kind: Line, end: {-40, 0, 40}}, {kind: Line, end: {-40, 0, -40}}]}\n"
        " pcg.Area: {rule: Repeat}\n}\n", NULL), 0);
    for (int i = 0; i < 32; i ++) {
        ecs_progress(world, 0);
    }
    ecs_entity_t pillar = ecs_lookup(world, "Pillar");
    test_int(ecs_count_id(world, pillar), 18);
    bool seen[320] = {0};
    ecs_iter_t it = ecs_each_id(world, pillar);
    while (ecs_each_next(&it)) {
        for (int i = 0; i < it.count; i ++) {
            const PcgSocket *socket = ecs_get_id(world, it.entities[i], pillar);
            int slot = socket->index;
            test_assert(slot >= 0 && slot < 320);
            test_assert(slot <= 4 || (slot >= 156 && slot <= 164) || slot >= 316);
            test_assert(!seen[slot]);
            seen[slot] = true;
        }
    }
    ecs_fini(world);
}

void Pcg_linear_station(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "stations",
        "using box.world\nusing box.geometry\nusing box.transform\n"
        "template Plank : pcg.Span {}\n"
        "Plank beam(width: 1) {\n"
        " Path3D: {start: {-6, -2, -3}, segments: ["
        " {kind: PathCentripetal, end: {-3, 0, -3}},"
        " {kind: PathCentripetal, end: {0, 2, -3}},"
        " {kind: PathCentripetal, end: {3, 4, -3}},"
        " {kind: Line, end: {9, 4, -3}}]}\n"
        " PathPoints: {points: [{1, 1}, {2, 2}, {4, 5}, {2, 3}, {2, 3}]}\n}\n", NULL), 0);
    ecs_progress(world, 0);
    ecs_entity_t beam = ecs_lookup(world, "beam");
    ecs_entity_t type = ecs_lookup(world, "Plank");
    for (int i = 0; i <= 12; i ++) {
        float u = (float)i / 12;
        PcgNear p = box_pcg_nearest(world, type, (vec3){-3 + 3 * u, 0, 0}, 8);
        test_uint(p.entity, beam);
        test_assert(fabsf(p.distance - (2 - u)) < 0.001f);
        test_assert(fabsf(p.bottom - 2 * u) < 0.001f);
        test_assert(fabsf(p.top - (2 + 5 * u)) < 0.001f);
    }
    ecs_fini(world);
}

void Pcg_cutout_inputs(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Box, {12, 2, 2});
    ecs_set(world, wall, Position, {0, 0, 0});
    ecs_entity_t other = ecs_new(world);
    ecs_set(world, other, Box, {12, 2, 2});
    ecs_set(world, other, Position, {0, 0, 0});
    ecs_entity_t sources[8];
    for (int i = 0; i < 8; i ++) {
        sources[i] = ecs_new(world);
        ecs_set(world, sources[i], Box, {0.5f, 1, 1});
        ecs_set(world, sources[i], Position, {i - 4, 0, 0});
        ecs_set(world, sources[i], Cutout, {.target = wall});
    }
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    uint32_t at = ecs_get(world, wall, ShapeMesh)->cuts;
    test_assert(at != 0);
    test_assert(box_cut_contains(world, at, (vec3){-2, 0, 0}));
    test_assert(!box_cut_contains_except(world, at, (vec3){-2, 0, 0}, sources[2]));
    ecs_set(world, sources[2], Cutout, {.target = other});
    ecs_delete(world, sources[5]);
    ecs_set(world, sources[0], Position, {4, 0, 0});
    ecs_progress(world, 0);
    test_uint(ecs_get(world, wall, ShapeMesh)->cuts, at);
    test_assert(!box_cut_contains(world, at, (vec3){-2, 0, 0}));
    test_assert(!box_cut_contains(world, at, (vec3){1, 0, 0}));
    test_assert(!box_cut_contains(world, at, (vec3){-4, 0, 0}));
    test_assert(box_cut_contains(world, at, (vec3){4, 0, 0}));
    test_assert(box_cut_contains(world, at, (vec3){-1, 0, 0}));
    uint32_t second = ecs_get(world, other, ShapeMesh)->cuts;
    test_assert(box_cut_contains(world, second, (vec3){-2, 0, 0}));
    ecs_enable(world, sources[2], false);
    ecs_progress(world, 0);
    test_uint(ecs_get(world, other, ShapeMesh)->cuts, 0);
    ecs_enable(world, sources[2], true);
    ecs_progress(world, 0);
    second = ecs_get(world, other, ShapeMesh)->cuts;
    test_assert(box_cut_contains(world, second, (vec3){-2, 0, 0}));
    ecs_fini(world);
}

void Pcg_cutout_descendants(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t host = ecs_new(world);
    ecs_set(world, host, Position, {0, 0, 0});
    ecs_set(world, host, Box, {12, 4, 2});
    ecs_entity_t group = ecs_new(world);
    ecs_set(world, group, Position, {-2, 0, 0});
    ecs_entity_t cut = ecs_new(world);
    ecs_set(world, cut, Cutout, {.target = host, .shape = group});
    ecs_progress(world, 0);
    ecs_entity_t first = ecs_new_w_pair(world, EcsChildOf, group);
    ecs_set(world, first, Position, {0, 0, 0});
    ecs_set(world, first, Box, {1, 1, 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    uint32_t at = ecs_get(world, host, ShapeMesh)->cuts;
    test_assert(box_cut_contains(world, at, (vec3){-2, 0, 0}));
    ecs_entity_t next = ecs_new_w_pair(world, EcsChildOf, group);
    ecs_set(world, next, Position, {2, 0, 0});
    ecs_set(world, next, Box, {1, 1, 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_assert(box_cut_contains(world, at, (vec3){0, 0, 0}));
    ecs_remove_pair(world, first, EcsChildOf, group);
    ecs_set(world, group, Position, {1, 0, 0});
    ecs_progress(world, 0);
    test_assert(!box_cut_contains(world, at, (vec3){-2, 0, 0}));
    test_assert(!box_cut_contains(world, at, (vec3){1, 0, 0}));
    test_assert(box_cut_contains(world, at, (vec3){3, 0, 0}));
    ecs_delete(world, group);
    ecs_progress(world, 0);
    test_uint(ecs_get(world, host, ShapeMesh)->cuts, 0);
    ecs_fini(world);
}

void Pcg_cutout_shared_mask(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "mask",
        "using box.geometry\nusing box.transform\n"
        "surface { Position: {}; Box: {10, 4, 2} }\n"
        "shape { Position: {}; Mesh3: {vertices: [{-1, -1, 0}, {1, -1, 0}, {-1, 1, 0}]} }\n",
        NULL), 0);
    ecs_entity_t shape = ecs_lookup(world, "shape");
    ecs_entity_t surface = ecs_lookup(world, "surface");
    ecs_entity_t a = ecs_new(world);
    ecs_entity_t b = ecs_new(world);
    Cutout cut = {.target = surface, .shape = shape, .mode = CutProjected, .axis = CutZ};
    ecs_set_ptr(world, a, Cutout, &cut);
    ecs_set_ptr(world, b, Cutout, &cut);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    uint32_t at = ecs_get(world, surface, ShapeMesh)->cuts;
    test_assert(box_cut_contains_except(world, at, (vec3){-0.3f, -0.3f, 0}, a));
    test_assert(box_cut_contains_except(world, at, (vec3){-0.3f, -0.3f, 0}, b));
    ecs_delete(world, a);
    ecs_progress(world, 0);
    test_assert(box_cut_contains(world, at, (vec3){-0.3f, -0.3f, 0}));
    test_assert(!box_cut_contains_except(world, at, (vec3){-0.3f, -0.3f, 0}, b));
    for (int i = 0; i < 32; i ++) {
        float x = i % 2 ? 1 : -1;
        ecs_set(world, shape, Position, {x, 0, 0});
        ecs_progress(world, 0);
        test_assert(box_cut_contains(world, at, (vec3){x - 0.3f, -0.3f, 0}));
        test_assert(!box_cut_contains(world, at, (vec3){x + 0.3f, 0.3f, 0}));
    }
    ecs_delete(world, b);
    ecs_progress(world, 0);
    test_uint(ecs_get(world, surface, ShapeMesh)->cuts, 0);
    ecs_fini(world);
}

void Pcg_socket_reparent(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "socket_reparent",
        "using box.world\n"
        "template Bracket : pcg.Socket {}\n"
        "pcg.Rule Rules { pcg.At: {emit: Bracket} }\n"
        "root { pcg.Area: {rule: Rules}\n"
        "  branch { limb { socket { pcg.SocketFrame: {width: 2} } } }\n"
        "}\n"
        "outside {}\n", NULL), 0);
    ecs_entity_t branch = ecs_lookup(world, "root.branch");
    ecs_entity_t bracket = ecs_lookup(world, "Bracket");
    ecs_entity_t outside = ecs_lookup(world, "outside");
    ecs_entity_t root = ecs_lookup(world, "root");
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, bracket), 1);
    ecs_add_pair(world, branch, EcsChildOf, outside);
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, bracket), 0);
    ecs_add_pair(world, branch, EcsChildOf, root);
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, bracket), 1);
    ecs_fini(world);
}

void Pcg_socket_groups(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "groups",
        "using box.world\n"
        "A {}\nB {}\n"
        "template AnySocket : pcg.Socket {}\n"
        "template Bracket : pcg.Socket {}\n"
        "pcg.Rule Rules {\n"
        "  all { pcg.At: {emit: AnySocket} }\n"
        "  some { pcg.At: {kind: A, emit: Bracket} }\n"
        "}\n"
        "root { pcg.Area: {rule: Rules}\n"
        "  first { pcg.SocketFrame: {kind: A, width: 1} }\n"
        "  middle { pcg.SocketFrame: {kind: B, width: 4} }\n"
        "  nested { last { pcg.SocketFrame: {kind: A, width: 2} } }\n"
        "  blank { pcg.SocketFrame: {width: 8} }\n"
        "}\n"
        "outside { pcg.SocketFrame: {kind: A} }\n", NULL), 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_entity_t any = ecs_lookup(world, "AnySocket");
    ecs_entity_t bracket = ecs_lookup(world, "Bracket");
    test_int(ecs_count_id(world, any), 4);
    test_int(ecs_count_id(world, bracket), 2);
    ecs_iter_t it = ecs_each_id(world, bracket);
    int indices = 0, widths = 0;
    while (ecs_each_next(&it)) {
        for (int i = 0; i < it.count; i ++) {
            const PcgSocket *socket = ecs_get_id(world, it.entities[i], bracket);
            indices |= 1 << socket->index;
            widths += socket->width;
        }
    }
    test_int(indices, 3);
    test_int(widths, 3);
    ecs_entity_t e = ecs_lookup(world, "root.middle");
    ecs_set(world, e, PcgSocketFrame, {.kind = ecs_lookup(world, "A"), .width = 5});
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, any), 4);
    test_int(ecs_count_id(world, bracket), 3);
    ecs_delete(world, ecs_lookup(world, "root.nested"));
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, any), 3);
    test_int(ecs_count_id(world, bracket), 2);
    ecs_fini(world);
}

void Pcg_dense_scatter_chunks(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_entity_t rule = ecs_lookup(world, "Forest");
    ecs_entity_t scatter = ecs_lookup(world, "Forest.trees");
    PcgScatter *s = ecs_get_mut(world, scatter, PcgScatter);
    s->density = 50;
    s->mode = ScatterRandom;
    s->spacing = 0;
    ecs_modified(world, scatter, PcgScatter);
    ecs_entity_t areas[2];
    for (int k = 0; k < 2; k ++) {
        areas[k] = ecs_new(world);
        ecs_set(world, areas[k], Position, {0, 0, 0});
        ecs_set(world, areas[k], Rectangle, {{56, 48}});
        ecs_set(world, areas[k], PcgArea, {.rule = rule, .seed = 19, .chunk = k ? 64 : 0});
    }
    ecs_progress(world, 0);
    for (int k = 0; k < 2; k ++) {
        const PcgStatus *regular = ecs_get(world, areas[1], PcgStatus);
        const PcgStatus *auto_size = ecs_get(world, areas[0], PcgStatus);
        test_int(regular->chunks, 4);
        test_assert(regular->instances > 1000);
        test_int(auto_size->instances, regular->instances);
        test_int(auto_size->candidates, regular->candidates);
        test_bool(auto_size->chunks > 4, k == 0);
        ecs_iter_t it = ecs_children(world, areas[1]);
        while (ecs_children_next(&it)) {
            for (int i = 0; i < it.count; i ++) {
                uint64_t id = box_pcg_instance_id(world, it.entities[i]);
                test_assert(id != 0);
                test_assert(box_pcg_instance(world, areas[0], id) != 0);
            }
        }
        if (!k) {
            for (int i = 0; i < 2; i ++) {
                ecs_set(world, areas[i], PcgArea, {.rule = rule, .seed = 20, .chunk = 64});
            }
            ecs_progress(world, 0);
        }
    }
    ecs_fini(world);
}

void Pcg_scatter_script_defaults(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    const char *script =
        "using box.world\n"
        "using box.terrain\n"
        "prefab Rock {}\n"
        "Rocks { pcg.Rule; pcg.Scatter: {density: 100, mode: ScatterRandom, emit: Rock} }\n"
        "field { Rectangle: {size: {36, 36}}; pcg.Area: {rule: Rocks} }\n"
        "fixed { Rectangle: {size: {36, 36}}; pcg.Area: {rule: Rocks, chunk: 64} }\n";
    test_int(ecs_script_run(world, "areas", script, NULL), 0);
    ecs_progress(world, 0);
    const PcgStatus *field = ecs_get(world, ecs_lookup(world, "field"), PcgStatus);
    const PcgStatus *fixed = ecs_get(world, ecs_lookup(world, "fixed"), PcgStatus);
    test_assert(field && fixed);
    test_int(fixed->chunks, 4);
    test_assert(field->chunks > fixed->chunks);
    test_assert(field->instances > 0);
    test_int(field->instances, fixed->instances);
    ecs_fini(world);
}

void Pcg_socket_parent_component(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "parent_component",
        "using box.world\n"
        "template Bracket : pcg.Socket {}\n"
        "pcg.Rule Rules { pcg.At: {emit: Bracket} }\n"
        "root { pcg.Area: {rule: Rules} }\n"
        "outside {}\n", NULL), 0);
    ecs_entity_t root = ecs_lookup(world, "root");
    ecs_entity_t outside = ecs_lookup(world, "outside");
    ecs_entity_t bracket = ecs_lookup(world, "Bracket");
    ecs_entity_t branch = ecs_new(world);
    ecs_set(world, branch, EcsParent, {root});
    ecs_entity_t first = ecs_new(world);
    ecs_set(world, first, EcsParent, {branch});
    ecs_set(world, first, PcgSocketFrame, {.width = 2});
    ecs_entity_t second = ecs_new(world);
    ecs_set(world, second, EcsParent, {outside});
    ecs_set(world, second, PcgSocketFrame, {.width = 3});
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, bracket), 1);
    ecs_set(world, branch, EcsParent, {outside});
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, bracket), 0);
    ecs_set(world, second, EcsParent, {root});
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, bracket), 1);
    ecs_set(world, first, EcsParent, {root});
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, bracket), 2);
    ecs_fini(world);
}

void Pcg_nested_production_membership(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{80, 80}});
    ecs_set(world, area, PcgArea, {.rule = ecs_lookup(world, "Grove"), .seed = 6});
    ecs_progress(world, 0);
    int32_t count = ecs_get(world, area, PcgStatus)->instances;
    test_assert(count > 0);

    ecs_entity_t nested = ecs_lookup(world, "GroveBush");
    ecs_entity_t rock = ecs_lookup(world, "PcgRock");
    ecs_entity_t extra = ecs_entity(world, {.parent = nested, .name = "extra"});
    ecs_set(world, extra, PcgChoice, {.options = {{.emit = rock, .weight = 1}}});
    ecs_progress(world, 0);
    test_assert(ecs_get(world, area, PcgStatus)->instances > count);
    ecs_delete(world, extra);
    ecs_progress(world, 0);
    test_int(ecs_get(world, area, PcgStatus)->instances, count);
    ecs_fini(world);
}

void Pcg_model_variants(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "variants",
        "using box.world\n"
        "prefab A {}\n"
        "prefab B {}\n"
        "Tree { pcg.Variants: {models: [A, B]} }\n"
        "pcg.Rule Sapling { pcg.Place: {items: [{Tree, 1}]} }\n"
        "pcg.Rule Grove {\n"
        "  young { pcg.Scatter: {density: 10, emit: Sapling} }\n"
        "  old { pcg.Scatter: {density: 10, emit: Tree} }\n"
        "}", NULL), 0);
    ecs_entity_t a = ecs_lookup(world, "A");
    ecs_entity_t b = ecs_lookup(world, "B");
    ecs_entity_t trees = ecs_lookup(world, "Tree");
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{25, 25}});
    ecs_set(world, area, PcgArea, {.rule = ecs_lookup(world, "Grove"), .seed = 12});
    ecs_progress(world, 0);
    int32_t count = ecs_get(world, area, PcgStatus)->instances;
    test_bool(ecs_get(world, area, PcgStatus)->invalid, false);
    test_assert(count > 10);
    test_int(ecs_count_id(world, trees), count);
    test_assert(ecs_count_id(world, ecs_pair(EcsIsA, a)) > 0);
    test_assert(ecs_count_id(world, ecs_pair(EcsIsA, b)) > 0);

    for (int i = 0; i < 2; i ++) {
        ecs_iter_t it = ecs_children(world, area);
        while (ecs_children_next(&it)) {
            for (int j = 0; j < it.count; j ++) {
                ecs_entity_t child = it.entities[j];
                uint64_t id = box_pcg_instance_id(world, child);
                test_assert(id != 0);
                test_assert(ecs_has_id(world, child, trees));
                ecs_entity_t model = (id & 1) == (uint64_t)i ? a : b;
                test_assert(ecs_has_pair(world, child, EcsIsA, model));
            }
        }
        PcgVariants *v = ecs_get_mut(world, trees, PcgVariants);
        ecs_entity_t *models = ecs_vec_first(&v->models);
        models[0] = b;
        models[1] = a;
        ecs_modified(world, trees, PcgVariants);
        ecs_progress(world, 0);
        test_int(ecs_get(world, area, PcgStatus)->instances, count);
    }
    ecs_fini(world);
}

void Pcg_variant_replacement(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "initial",
        "using box.world\n"
        "prefab A {}\n"
        "Tree { pcg.Variants: {models: [A]} }\n"
        "pcg.Rule Grove { plants { pcg.Scatter: {density: 10, emit: Tree} } }",
        NULL), 0);
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{8, 8}});
    ecs_set(world, area, PcgArea, {.rule = ecs_lookup(world, "Grove"), .seed = 2});
    ecs_progress(world, 0);
    int32_t count = ecs_get(world, area, PcgStatus)->instances;
    test_assert(count > 0);
    ecs_entity_t trees = ecs_lookup(world, "Tree");
    test_int(ecs_count_id(world, trees), count);
    test_int(ecs_script_run(world, "replacement",
        "using box.world\n"
        "Grove { plants { pcg.Scatter: {density: 10, emit: A} } }",
        NULL), 0);
    ecs_progress(world, 0);
    test_int(ecs_get(world, area, PcgStatus)->instances, count);
    test_int(ecs_count_id(world, ecs_pair(EcsIsA, ecs_lookup(world, "A"))), count);
    test_int(ecs_count_id(world, trees), 0);
    ecs_fini(world);
}

void Pcg_link_lost_claim(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "lost_claim",
        "using box.world\nusing box.transform\n"
        "Port {}\nGroup {}\n"
        "template Cable : pcg.Span {}\n"
        "template Anchor : pcg.Claimed { socket { pcg.SocketFrame: {kind: Port} } }\n"
        "pcg.Rule Lines { pcg.Link: {kind: Port, facing: 0.8, emit: Cable} }\n"
        "area { pcg.Area: {rule: Lines}\n"
        " a { Position: {}; pcg.SocketFrame: {kind: Port} }\n"
        " b { Position: {0, 0, 2}; Rotation: {0, 3.14159265, 0}\n"
        "   pcg.Claim: {group: Group, size: {1, 1, 1}, priority: 1, emit: Anchor} }\n"
        "}\n", NULL), 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_entity_t cable = ecs_lookup(world, "Cable");
    ecs_entity_t anchor = ecs_lookup(world, "Anchor");
    test_int(ecs_count_id(world, anchor), 1);
    test_int(ecs_count_id(world, cable), 1);
    ecs_entity_t blocker = ecs_new(world);
    ecs_set(world, blocker, Position, {0, 0, 2});
    ecs_set(world, blocker, PcgClaim, {.group = ecs_lookup(world, "Group"),
        .size = {1, 1, 1}, .priority = 2});
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, anchor), 0);
    test_int(ecs_count_id(world, cable), 0);
    ecs_delete(world, blocker);
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, anchor), 1);
    test_int(ecs_count_id(world, cable), 1);
    ecs_fini(world);
}

void Pcg_link_keeps_owner(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "keep_owner",
        "using box.world\nusing box.transform\n"
        "Port {}\ntemplate Cable : pcg.Span {}\n"
        "pcg.Rule Lines { pcg.Link: {kind: Port, facing: 0.8, emit: Cable} }\n"
        "area { pcg.Area: {rule: Lines}\n"
        " a { Position: {}; Rotation: {}; pcg.SocketFrame: {kind: Port} }\n"
        " b { Position: {0, 0, 2}; Rotation: {0, 3.14159265, 0}; pcg.SocketFrame: {kind: Port} }\n"
        "}\n", NULL), 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_entity_t cable = ecs_lookup(world, "Cable");
    test_int(ecs_count_id(world, cable), 1);
    ecs_iter_t it = ecs_each_id(world, cable);
    test_assert(ecs_each_next(&it));
    ecs_entity_t line = it.entities[0];
    ecs_iter_fini(&it);
    ecs_entity_t owner = ecs_get_parent(world, line);
    int32_t seed = ((const PcgSpan*)ecs_get_id(world, line, cable))->seed;
    ecs_add_id(world, owner, ecs_new(world));
    ecs_modified(world, owner, Position);
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, cable), 1);
    test_assert(ecs_is_alive(world, line));
    test_uint(ecs_get_parent(world, line), owner);
    test_int(((const PcgSpan*)ecs_get_id(world, line, cable))->seed, seed);
    ecs_fini(world);
}

void Pcg_socket_output_tables(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "socket_tables",
        "using box.world\n"
        "template Bracket : pcg.Socket {}\n"
        "pcg.Rule Rules { pcg.At: {emit: Bracket} }\n"
        "root { pcg.Area: {rule: Rules} }\n", NULL), 0);
    ecs_entity_t root = ecs_lookup(world, "root");
    ecs_entity_t bracket = ecs_lookup(world, "Bracket");
    ecs_entity_t sockets[32];
    for (int i = 0; i < 32; i ++) {
        sockets[i] = ecs_new_w_parent(world, root, NULL);
        ecs_set(world, sockets[i], PcgSocketFrame, {.width = i + 1});
    }
    ecs_progress(world, 0);
    int tables = 0, outputs = 0;
    ecs_iter_t it = ecs_each_id(world, bracket);
    while (ecs_each_next(&it)) {
        tables ++;
        outputs += it.count;
        for (int i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            ecs_entity_t parent = ecs_get_parent(world, e);
            test_uint(ecs_get_parent(world, parent), root);
            test_uint(ecs_lookup_child(world, parent, ecs_get_name(world, e)), e);
            const PcgSocket *socket = ecs_get_id(world, e, bracket);
            test_flt(socket->width, ecs_get(world, parent, PcgSocketFrame)->width);
        }
    }
    test_int(outputs, 32);
    test_int(tables, 1);
    ecs_delete(world, sockets[0]);
    ecs_progress(world, 0);
    test_int(ecs_count_id(world, bracket), 31);
    ecs_fini(world);
}

void Pcg_claim_output_order(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "output_order",
        "using box.world\n"
        "Outer {}\nInner {}\n"
        "template ParentClaim : pcg.Claimed {\n"
        "  part { pcg.Claim: {group: Inner, size: {1, 1, 1}} }\n"
        "}\n"
        "a { pcg.Claim: {group: Outer, size: {1, 1, 1}, force: true, emit: ParentClaim} }\n"
        "b { pcg.Claim: {group: Outer, size: {1, 1, 1}, force: true, emit: ParentClaim} }\n",
        NULL), 0);
    ecs_entity_t a = ecs_lookup(world, "a");
    ecs_entity_t occupied = ecs_lookup_symbol(world, "PcgOccupied", false, false);
    const char *part_a = "a.out_0000000000000001.part";
    const char *part_b = "b.out_0000000000000001.part";
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_assert(ecs_has_id(world, ecs_lookup(world, part_a), occupied));
    test_assert(!ecs_has_id(world, ecs_lookup(world, part_b), occupied));
    ecs_get_mut(world, a, PcgClaim)->size[0] = 0;
    ecs_modified(world, a, PcgClaim);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_uint(ecs_lookup(world, part_a), 0);
    test_assert(ecs_has_id(world, ecs_lookup(world, part_b), occupied));
    ecs_get_mut(world, a, PcgClaim)->size[0] = 1;
    ecs_modified(world, a, PcgClaim);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_assert(ecs_has_id(world, ecs_lookup(world, part_a), occupied));
    test_assert(!ecs_has_id(world, ecs_lookup(world, part_b), occupied));
    ecs_fini(world);
}

void Pcg_cutout_follows_body(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t sea = ecs_new(world);
    ecs_set(world, sea, Position, {0, 0, 0});
    ecs_set(world, sea, Box, {40, 0.1f, 40});

    // A hull that drifts along x, with a part that cuts the sea above and below it
    ecs_entity_t hull = ecs_new(world);
    ecs_set(world, hull, Position, {0, 20, 0});
    ecs_set(world, hull, Box, {2, 1, 2});
    ecs_set(world, hull, RigidBody, {.velocity = {6, 0, 0}});
    ecs_entity_t part = ecs_new_w_pair(world, EcsChildOf, hull);
    ecs_set(world, part, Position, {0, 0, 0});
    ecs_set(world, part, Box, {2, 1, 2});
    ecs_set(world, part, Cutout, {.target = sea, .mode = CutProjected, .axis = CutY});
    ecs_progress(world, 1.0f / 60);
    ecs_progress(world, 1.0f / 60);
    test_assert(box_cut_contains(world, ecs_get(world, sea, ShapeMesh)->cuts, (vec3){0, 0, 0}));

    for (int32_t i = 0; i < 60; i ++) {
        ecs_progress(world, 1.0f / 60);
    }

    float x = (float)ecs_get(world, hull, Position)->x;
    uint32_t at = ecs_get(world, sea, ShapeMesh)->cuts;
    test_assert(x > 4);
    test_assert(box_cut_contains(world, at, (vec3){x, 0, 0}));
    test_assert(!box_cut_contains(world, at, (vec3){0, 0, 0}));

    ecs_fini(world);
}
