/**
 * @file PcgLayout.c
 * @brief The layout of a pcg.Area placed on the GPU, without a renderer: Lots, Inset and Along
 * make fixed points the GPU grounds, grades read the authored ground through a TerrainAnchor in
 * place of a probe, and the ground conditions of the layout become gates on those anchors.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "terrain.h"
#include "modifier.h"
#include "place.h"

void PcgLayout_regions_fixed_points(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_regions.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t height = ecs_new(world);
    ecs_set(world, height, TexConstant, {.value = {0, 0, 0, 0}});
    ecs_entity_t terrain = ecs_entity(world, { .name = "rg_land" });
    ecs_set(world, terrain, Terrain, {.height = height, .tile_size = 16, .resolution = 17,
        .levels = 2, .budget = 1000});
    const char *rules[2] = { "RgStreet", "RgFencedLot" };
    int32_t r, i, k;
    for (r = 0; r < 2; r ++) {
        ecs_entity_t rule = ecs_lookup(world, rules[r]);
        test_assert(rule != 0);
        ecs_entity_t cpu = ecs_new(world);
        ecs_set(world, cpu, Position, {0, 0, 0});
        ecs_set(world, cpu, Rectangle, {{60, 60}});
        ecs_set(world, cpu, PcgArea, { .rule = rule, .seed = 3 });
        ecs_entity_t gpu = ecs_entity(world, { .parent = terrain });
        ecs_set(world, gpu, Position, {0, 0, 0});
        ecs_set(world, gpu, Rectangle, {{60, 60}});
        ecs_set(world, gpu, PcgArea, { .rule = rule, .seed = 3, .ground = terrain,
            .gpu = true });
        ecs_progress(world, 0);
        ecs_progress(world, 0);

        const PcgStatus *s = ecs_get(world, cpu, PcgStatus);
        test_assert(s != NULL);
        test_bool(s->invalid, false);
        test_int(s->pending, 0);
        test_assert(s->instances > 4);
        int32_t count, found = 0;
        const box_pcg_fixed_t *fixed = box_pcg_area_fixed(world, gpu, &count);
        test_int(count, s->instances);
        for (k = 1; k < count; k ++) {
            test_assert(fixed[k - 1].id < fixed[k].id);
        }

        ecs_iter_t it = ecs_children(world, cpu);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                ecs_entity_t e = it.entities[i];
                uint64_t id = box_pcg_instance_id(world, e);
                if (!id) {
                    continue;
                }

                const Position *p = ecs_get(world, e, Position);
                const Rotation *rot = ecs_get(world, e, Rotation);
                for (k = 0; k < count && fixed[k].id != id; k ++) { }
                test_assert(k < count);
                test_assert(ecs_has_pair(world, e, EcsIsA, fixed[k].prefab));
                test_assert(fabs(fixed[k].p.x - p->x) < 1e-3);
                test_assert(fabs(fixed[k].p.z - p->z) < 1e-3);
                test_assert(fabs(fixed[k].p.y) < 1e-3);
                test_assert(fabs(fixed[k].r.y - rot->y) < 1e-4);
                test_int(fixed[k].anchor, 0);
                found ++;
            }
        }

        test_int(found, count);
        it = ecs_children(world, gpu);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                test_assert(!box_pcg_instance_id(world, it.entities[i]));
            }
        }

        ecs_delete(world, cpu);
        ecs_delete(world, gpu);
    }

    ecs_fini(world);
}

void PcgLayout_grade_anchor_no_probe(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_regions.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t height = ecs_new(world);
    ecs_set(world, height, TexConstant, {.value = {0, 0, 0, 0}});
    ecs_entity_t terrain = ecs_entity(world, { .name = "rg_land" });
    ecs_set(world, terrain, Terrain, {.height = height, .tile_size = 16, .resolution = 17,
        .levels = 2, .budget = 1000});
    ecs_entity_t area = ecs_entity(world, { .name = "town", .parent = terrain });
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{60, 60}});
    ecs_set(world, area, PcgArea, { .rule = ecs_lookup(world, "RgLevelStreet"), .seed = 3,
        .ground = terrain, .gpu = true });
    int32_t f, i, mods = 0, count;
    for (f = 0; f < 4; f ++) {
        ecs_progress(world, 0);
    }

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_assert(s != NULL);
    test_bool(s->invalid, false);
    test_bool(s->layout, true);
    test_assert(s->modifiers >= 6);
    box_pcg_area_fixed(world, area, &count);
    test_int(count, s->modifiers);
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const TerrainModifier *m = ecs_get(world, it.entities[i], TerrainModifier);
            if (!m) {
                continue;
            }

            test_int(m->op, ModifierFlatten);
            test_int(m->target, TargetGround);
            const TerrainAnchor *anchor = ecs_get(world, m->source, TerrainAnchor);
            test_assert(anchor != NULL);
            test_flt(anchor->height[3], 0);
            test_flt(anchor->slope[3], 0);
            test_flt(anchor->factor, 1);
            test_assert(ecs_has_pair(world, m->source, EcsChildOf, area));
            const TerrainModifierStatus *ms = ecs_get(world, it.entities[i],
                TerrainModifierStatus);
            test_assert(ms != NULL);
            test_bool(ms->resolved, true);
            mods ++;
        }
    }

    test_int(mods, s->modifiers);
    const box_terrain_modifiers_t *list = box_terrain_modifiers_get(world, terrain);
    test_assert(list != NULL);
    box_terrain_modifier_t **ms = ecs_vec_first(&list->list);
    for (i = 0; i < ecs_vec_count(&list->list); i ++) {
        test_assert(ms[i]->anchor != 0);
        test_int(ecs_vec_count(&ms[i]->probes), 0);
    }

    test_int(ecs_vec_count(&list->list), mods);
    test_int(ecs_count_id(world, ecs_id(TextureReadback)), 0);
    ecs_fini(world);
}

void PcgLayout_gates_attached(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_regions.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t height = ecs_new(world);
    ecs_set(world, height, TexConstant, {.value = {0, 0, 0, 0}});
    ecs_entity_t terrain = ecs_entity(world, { .name = "rg_land" });
    ecs_set(world, terrain, Terrain, {.height = height, .tile_size = 16, .resolution = 17,
        .levels = 2, .budget = 1000});
    ecs_entity_t area = ecs_entity(world, { .name = "town", .parent = terrain });
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{60, 60}});
    ecs_set(world, area, PcgArea, { .rule = ecs_lookup(world, "RgLowStreet"), .seed = 3,
        .ground = terrain, .gpu = true });
    int32_t f, i, k, mods = 0, count;
    for (f = 0; f < 4; f ++) {
        ecs_progress(world, 0);
    }

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_assert(s != NULL);
    test_bool(s->invalid, false);
    test_assert(s->modifiers >= 6);
    const box_pcg_fixed_t *fixed = box_pcg_area_fixed(world, area, &count);
    test_int(count, s->modifiers);
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const TerrainModifier *m = ecs_get(world, it.entities[i], TerrainModifier);
            if (!m) {
                continue;
            }

            test_int(m->op, ModifierAdd);
            const TerrainAnchor *anchor = ecs_get(world, m->source, TerrainAnchor);
            test_assert(anchor != NULL);
            test_flt(anchor->height[0], -10);
            test_flt(anchor->height[1], 3);
            test_flt(anchor->height[3], 1);
            test_flt(anchor->slope[3], 0);
            test_flt(anchor->factor, 1);
            for (k = 0; k < count && fixed[k].anchor != m->source; k ++) { }
            test_assert(k < count);
            mods ++;
        }
    }

    test_int(mods, s->modifiers);
    for (k = 0; k < count; k ++) {
        test_assert(ecs_has(world, fixed[k].anchor, TerrainAnchor));
        test_flt(fixed[k].p.y, 0);
    }

    ecs_fini(world);
}
