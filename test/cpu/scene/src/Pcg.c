/**
 * @file Pcg.c
 * @brief pcg: deterministic ids, chunks that join without doubles, edits that change only the
 * instances they affect, overrides that survive an evaluation, and the productions Scatter,
 * Cluster, Choice, Place and When on the plane, and When.materials and the productions bound to
 * a material on a terrain whose query tiles the tests store themselves.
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
static int pcg_id_cmp(
    const void *a,
    const void *b)
{
    uint64_t ia = *(const uint64_t*)a, ib = *(const uint64_t*)b;

    return (ia > ib) - (ia < ib);
}

/** A flat terrain of two materials, rock where x >= 0 once the tests store its rule images */
static const char *pcg_material_scene =
    "using box.texture\n"
    "using box.terrain\n"
    "using box.transform\n"
    "using box.world\n"
    "prefab PmTree {}\n"
    "pm_grass { TerrainMaterial: {} }\n"
    "pm_rock {\n"
    "  TerrainMaterial: {}\n"
    "  pcg.Scatter: {density: 25, seed: 3, emit: PmTree}\n"
    "}\n"
    "pm_rule { nodes.Noise: {frequency: 0.1} }\n"
    "pm_zero { nodes.Constant: {value: {0, 0, 0, 0}} }\n"
    "pm_flat { nodes.Split: {input: pm_zero, channel: ChannelR} }\n"
    "pm_biome { Biome: {layers: [{material: pm_grass}, {material: pm_rock, weight: pm_rule}]} }\n"
    "pm_land {\n"
    "  Terrain: {height: pm_flat, biome: pm_biome, tile_size: 16, resolution: 17, levels: 2,\n"
    "    budget: 1000, query_spacing: 0.5, query_radius: 40}\n"
    "}\n"
    "PmForest {\n"
    "  pcg.Rule\n"
    "  trees { pcg.Scatter: {density: 25, seed: 3, emit: PmTree} }\n"
    "}\n"
    "PmRocky {\n"
    "  pcg.Rule\n"
    "  trees {\n"
    "    pcg.Scatter: {density: 25, seed: 3, emit: PmTree}\n"
    "    pcg.When: {materials: [pm_rock], material_min: 0.5}\n"
    "  }\n"
    "}\n";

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

void Pcg_when_materials(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {0, 10, 0});
    ecs_add_id(world, focus, WorldFocus);
    test_assert(ecs_script_run(world, "pcg_materials", pcg_material_scene, NULL) == 0);
    ecs_entity_t terrain = ecs_lookup(world, "pm_land");
    ecs_entity_t all = ecs_new(world), rocky = ecs_new(world);
    ecs_set(world, all, Position, {0, 0, 0});
    ecs_set(world, all, Rectangle, {{40, 40}});
    ecs_set(world, all, PcgArea, {
        .rule = ecs_lookup(world, "PmForest"), .seed = 1, .ground = terrain, .chunk = 16 });
    ecs_set(world, rocky, Position, {0, 0, 0});
    ecs_set(world, rocky, Rectangle, {{40, 40}});
    ecs_set(world, rocky, PcgArea, {
        .rule = ecs_lookup(world, "PmRocky"), .seed = 1, .ground = terrain, .chunk = 16 });
    box_textures_t *textures = box_textures_get(world);
    int32_t f, i, k, t, x, z, count;
    for (f = 0; f < 12; f ++) {
        box_terrain_query_tile_t *const *tiles = box_terrain_query_tiles(world, terrain, &count);
        for (t = 0; t < count; t ++) {
            box_terrain_query_control_t *ctl = tiles[t]->control;
            box_texture_copy_t copy;
            if (!box_texture_readback(world, tiles[t]->heights, &copy)) {
                int32_t n = tiles[t]->texels;
                float *heights = ecs_os_calloc_n(float, n * n);
                box_texture_copy_t previous = {0};
                box_texture_readback(world, tiles[t]->heights, &previous);
                box_texture_readback_store(textures,
                    box_texture_readback_get(textures, tiles[t]->heights), heights, n, n,
                    ReadbackR32Float, (uint32_t)previous.revision + 1, 0);
            }

            for (k = 0; ctl && k < ctl->rule_count; k ++) {
                int32_t n = ctl->texels;
                if (box_texture_readback(world, ctl->rules[k], &copy)) {
                    continue;
                }

                uint8_t *data = ecs_os_calloc_n(uint8_t, n * n * 4);
                for (z = 0; z < n; z ++) {
                    for (x = 0; x < n; x ++) {
                        double wx = ctl->window[0] + (double)x * ctl->window[2] / (double)(n - 1);
                        data[(z * n + x) * 4] = 255;
                        data[(z * n + x) * 4 + 1] = wx >= 0 ? 255 : 0;
                    }
                }

                box_texture_readback_store(textures,
                    box_texture_readback_get(textures, ctl->rules[k]), data, n, n,
                    ReadbackRGBA8, 1, 0);
            }
        }

        ecs_progress(world, 0);
    }

    const PcgStatus *sa = ecs_get(world, all, PcgStatus);
    const PcgStatus *sr = ecs_get(world, rocky, PcgStatus);
    test_int(sa->pending, 0);
    test_int(sr->pending, 0);
    test_bool(sr->invalid, false);
    test_assert(sa->instances > 200);
    test_assert(sr->instances > sa->instances / 3 && sr->instances < sa->instances * 2 / 3);
    int32_t n = 0;
    ecs_iter_t it = ecs_children(world, rocky);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            if (box_pcg_instance_id(world, it.entities[i])) {
                const Position *p = ecs_get(world, it.entities[i], Position);
                test_assert(p->x > -1.25);
                test_assert(box_pcg_instance(world, all,
                    box_pcg_instance_id(world, it.entities[i])) != 0);
                n ++;
            }
        }
    }

    test_int(n, sr->instances);
    ecs_fini(world);
}

void Pcg_material_productions(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {0, 10, 0});
    ecs_add_id(world, focus, WorldFocus);
    test_assert(ecs_script_run(world, "pcg_materials", pcg_material_scene, NULL) == 0);
    ecs_entity_t terrain = ecs_lookup(world, "pm_land");
    ecs_entity_t tree = ecs_lookup(world, "PmTree");
    ecs_entity_t all = ecs_new(world), bound = ecs_new(world);
    ecs_set(world, all, Position, {0, 0, 0});
    ecs_set(world, all, Rectangle, {{40, 40}});
    ecs_set(world, all, PcgArea, {
        .rule = ecs_lookup(world, "PmForest"), .seed = 1, .ground = terrain });
    ecs_set(world, bound, Position, {0, 0, 0});
    ecs_set(world, bound, Rectangle, {{40, 40}});
    ecs_set(world, bound, PcgArea, { .seed = 1, .ground = terrain, .materials = true });
    box_textures_t *textures = box_textures_get(world);
    int32_t f, i, k, t, x, z, count;
    for (f = 0; f < 12; f ++) {
        box_terrain_query_tile_t *const *tiles = box_terrain_query_tiles(world, terrain, &count);
        for (t = 0; t < count; t ++) {
            box_terrain_query_control_t *ctl = tiles[t]->control;
            box_texture_copy_t copy;
            if (!box_texture_readback(world, tiles[t]->heights, &copy)) {
                int32_t n = tiles[t]->texels;
                float *heights = ecs_os_calloc_n(float, n * n);
                box_texture_copy_t previous = {0};
                box_texture_readback(world, tiles[t]->heights, &previous);
                box_texture_readback_store(textures,
                    box_texture_readback_get(textures, tiles[t]->heights), heights, n, n,
                    ReadbackR32Float, (uint32_t)previous.revision + 1, 0);
            }

            for (k = 0; ctl && k < ctl->rule_count; k ++) {
                int32_t n = ctl->texels;
                if (box_texture_readback(world, ctl->rules[k], &copy)) {
                    continue;
                }

                uint8_t *data = ecs_os_calloc_n(uint8_t, n * n * 4);
                for (z = 0; z < n; z ++) {
                    for (x = 0; x < n; x ++) {
                        double wx = ctl->window[0] + (double)x * ctl->window[2] / (double)(n - 1);
                        data[(z * n + x) * 4] = 255;
                        data[(z * n + x) * 4 + 1] = wx >= 0 ? 255 : 0;
                    }
                }

                box_texture_readback_store(textures,
                    box_texture_readback_get(textures, ctl->rules[k]), data, n, n,
                    ReadbackRGBA8, 1, 0);
            }
        }

        ecs_progress(world, 0);
    }

    const PcgStatus *sa = ecs_get(world, all, PcgStatus);
    const PcgStatus *sb = ecs_get(world, bound, PcgStatus);
    test_int(sa->pending, 0);
    test_int(sb->pending, 0);
    test_bool(sb->invalid, false);
    test_assert(sa->instances > 200);
    test_assert(sb->instances > sa->instances / 3 && sb->instances < sa->instances * 2 / 3);
    int32_t n = 0, right = 0;
    ecs_iter_t it = ecs_children(world, bound);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            if (box_pcg_instance_id(world, it.entities[i])) {
                const Position *p = ecs_get(world, it.entities[i], Position);
                test_assert(ecs_has_pair(world, it.entities[i], EcsIsA, tree));
                test_assert(p->x > -4);
                right += p->x > 1;
                n ++;
            }
        }
    }

    test_int(n, sb->instances);
    test_assert(right > n * 3 / 4);

    ecs_entity_t rock = ecs_lookup(world, "pm_rock");
    ecs_remove(world, rock, PcgScatter);
    ecs_progress(world, 0);
    test_int(ecs_get(world, bound, PcgStatus)->instances, 0);
    ecs_fini(world);
}
