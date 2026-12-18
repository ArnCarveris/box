/**
 * @file TerrainModifier.c
 * @brief Tests for the height modifiers of a Terrain on the GPU backend: the heights of a
 * flatten, cut, fill, ramp, ground target, add and smooth match their analytic heights, tiles
 * meet with equal heights on their shared edges within and across levels, and the queried
 * heights equal the drawn ones.
 *
 * The scene is test/assets/terrain/modifiers.flecs: a plane whose height is a quarter of x, with
 * a modifier of each kind on it.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "render.h"
#include "terrain.h"
#include "modifier.h"
#include "texture.h"

void TerrainModifier_analytic_heights(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 64, .height = 48, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/modifiers.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "terrain_mods.plane");
    ecs_entity_t square = ecs_lookup(world, "terrain_mods.plane.square");
    test_assert(terrain != 0);
    test_assert(square != 0);

    const double points[][3] = {
        { -30, 0, 3 }, { -32, -2, 3 }, { -27, 3, 3 },
        { 2, 30, 0 }, { -2, 30, -0.5 }, { 3.5, 28, 0 },
        { 42, -30, 11 }, { 46, -30, 11.5 },
        { 0, -50, 4 }, { -10, -49, 3 }, { 10, -51.5, 5 },
        { 30, 30, 8.5 }, { 28, 32, 8.5 },
        { -30, 30, -7.5 }, { -27, 33, -6.75 },
        { 20, 0, 5 }, { -60, 0, -15 }
    };
    int32_t i, frame, count = (int32_t)(sizeof(points) / sizeof(points[0]));
    bool ready = false;
    for (frame = 0; frame < 600 && !ready; frame ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        const TerrainModifierStatus *s = ecs_get(world, square, TerrainModifierStatus);
        ready = s && s->resolved && box_terrain_resident(world, terrain, -64, -64, 64, 64);
    }

    test_bool(ready, true);
    for (frame = 0; frame < 30; frame ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    const TerrainModifierStatus *s = ecs_get(world, square, TerrainModifierStatus);
    test_assert(fabsf(s->target - 7.5f) < 1e-3f);
    for (i = 0; i < count; i ++) {
        float h = 0;
        test_bool(box_terrain_height(world, terrain, points[i][0], points[i][1], &h), true);
        if (fabs((double)h - points[i][2]) > 2e-3) {
            printf("at %g, %g: %g, expected %g\n", points[i][0], points[i][1], (double)h,
                points[i][2]);
        }

        test_assert(fabs((double)h - points[i][2]) <= 2e-3);
    }

    float base = 0, top = 0, side = 0;
    test_bool(box_terrain_height(world, terrain, -30, -20, &top), true);
    test_bool(box_terrain_height(world, terrain, -30, -24, &side), true);
    test_bool(box_terrain_height(world, terrain, -30, -35, &base), true);
    test_assert(fabsf(base - -7.5f) < 2e-3f);
    test_assert(top < -7.5f + 4.0f - 0.25f);
    test_assert(top > -7.5f + 1.0f);
    test_assert(side > -7.5f + 0.05f);

    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_int(stats.count.errors, 0);
    ecs_fini(world);
}

void TerrainModifier_shared_edges(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 64, .height = 48, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/modifiers.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "terrain_mods.plane");
    ecs_entity_t square = ecs_lookup(world, "terrain_mods.plane.square");
    test_assert(terrain != 0);

    const TerrainStatus *status = NULL;
    int32_t i, j, frame, count = 0;
    bool ready = false;
    for (frame = 0; frame < 600 && !ready; frame ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        status = ecs_get(world, terrain, TerrainStatus);
        const TerrainModifierStatus *s = ecs_get(world, square, TerrainModifierStatus);
        ready = status && !status->pending && status->drawn && s && s->resolved;
    }

    test_bool(ready, true);
    for (frame = 0; frame < 10; frame ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    test_assert(count > 0);
    for (i = 0; i < count; i ++) {
        ecs_set(world, tiles[i]->shape.texture, TextureReadback, {.keep = true});
        ecs_set(world, tiles[i]->shape.rough, TextureReadback, {.keep = true});
    }

    ready = false;
    for (frame = 0; frame < 600 && !ready; frame ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        tiles = box_terrain_tiles(world, terrain, &count);
        ready = true;
        for (i = 0; i < count && ready; i ++) {
            box_texture_copy_t a, b;
            ready = box_texture_readback(world, tiles[i]->shape.texture, &a) &&
                box_texture_readback(world, tiles[i]->shape.rough, &b) &&
                a.revision >= box_texture_revision(world, tiles[i]->shape.texture) &&
                b.revision >= box_texture_revision(world, tiles[i]->shape.rough);
        }
    }

    test_bool(ready, true);
    tiles = box_terrain_tiles(world, terrain, &count);
    int32_t same = 0, across = 0, modified = 0;
    float worst = 0;
    for (i = 0; i < count; i ++) {
        const TerrainTile *a = &tiles[i]->shape;
        const TextureGraph *ga = ecs_get(world, a->texture, TextureGraph);
        double cell = ga->window.width / (double)(a->resolution + 3);
        box_texture_copy_t ca, ra;
        test_bool(box_texture_readback(world, a->texture, &ca), true);
        test_bool(box_texture_readback(world, a->rough, &ra), true);
        test_int(ca.format, ReadbackR32Float);
        modified += tiles[i]->chains[0] != NULL;
        for (j = 0; j < count; j ++) {
            const TerrainTile *b = &tiles[j]->shape;
            if (i == j || (b->level != a->level && b->level != a->level + 1)) {
                continue;
            }

            const TextureGraph *gb = ecs_get(world, b->texture, TextureGraph);
            double bcell = gb->window.width / (double)(b->resolution + 3);
            box_texture_copy_t cb;
            test_bool(box_texture_readback(world, b->texture, &cb), true);
            bool coarser = b->level == a->level + 1;
            const box_texture_copy_t *src = coarser ? &ra : &ca;
            double step = coarser ? 2.0 * cell : cell;
            int32_t x, z;
            for (z = 0; z < src->height; z ++) {
                for (x = 0; x < src->width; x ++) {
                    double wx = ga->window.x + (double)x * step;
                    double wz = ga->window.z + (double)z * step;
                    double bx = (wx - gb->window.x) / bcell, bz = (wz - gb->window.z) / bcell;
                    int32_t ix = (int32_t)round(bx), iz = (int32_t)round(bz);
                    if (fabs(bx - ix) > 1e-6 || fabs(bz - iz) > 1e-6 || ix < 0 || iz < 0 ||
                        ix >= cb.width || iz >= cb.height)
                    {
                        continue;
                    }

                    float va = ((const float*)src->data)[z * src->width + x];
                    float vb = ((const float*)cb.data)[iz * cb.width + ix];
                    float d = fabsf(va - vb);
                    worst = d > worst ? d : worst;
                    same += !coarser;
                    across += coarser;
                }
            }
        }
    }

    printf("%d shared texels within levels, %d across, %d tiles with modifiers, worst %g\n",
        same, across, modified, (double)worst);
    test_assert(same > 0);
    test_assert(across > 0);
    test_assert(modified > 0);
    test_assert(worst <= 1e-3f);

    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_int(stats.count.errors, 0);
    ecs_fini(world);
}

void TerrainModifier_query_matches_drawn(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 64, .height = 48, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/modifiers.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "terrain_mods.plane");
    ecs_entity_t square = ecs_lookup(world, "terrain_mods.plane.square");
    test_assert(terrain != 0);

    const TerrainStatus *status = NULL;
    int32_t i, frame, count = 0;
    bool ready = false;
    for (frame = 0; frame < 600 && !ready; frame ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        status = ecs_get(world, terrain, TerrainStatus);
        const TerrainModifierStatus *s = ecs_get(world, square, TerrainModifierStatus);
        ready = status && !status->pending && status->drawn && s && s->resolved &&
            box_terrain_resident(world, terrain, -48, -48, 48, 48);
    }

    test_bool(ready, true);
    for (frame = 0; frame < 10; frame ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    for (i = 0; i < count; i ++) {
        if (tiles[i]->shape.level == 0) {
            ecs_set(world, tiles[i]->shape.texture, TextureReadback, {.keep = true});
        }
    }

    ready = false;
    for (frame = 0; frame < 600 && !ready; frame ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        tiles = box_terrain_tiles(world, terrain, &count);
        ready = true;
        for (i = 0; i < count && ready; i ++) {
            box_texture_copy_t a;
            ready = tiles[i]->shape.level != 0 ||
                (box_texture_readback(world, tiles[i]->shape.texture, &a) &&
                a.revision >= box_texture_revision(world, tiles[i]->shape.texture));
        }
    }

    test_bool(ready, true);
    tiles = box_terrain_tiles(world, terrain, &count);
    int32_t checked = 0, modified = 0;
    float worst = 0;
    for (i = 0; i < count; i ++) {
        const TerrainTile *a = &tiles[i]->shape;
        if (a->level != 0) {
            continue;
        }

        const TextureGraph *g = ecs_get(world, a->texture, TextureGraph);
        double cell = g->window.width / (double)(a->resolution + 3);
        box_texture_copy_t c;
        test_bool(box_texture_readback(world, a->texture, &c), true);
        modified += tiles[i]->chains[0] != NULL;
        int32_t x, z;
        for (z = 2; z < c.height - 2; z += 3) {
            for (x = 2; x < c.width - 2; x += 3) {
                double wx = g->window.x + (double)x * cell, wz = g->window.z + (double)z * cell;
                float q = 0;
                if (!box_terrain_height(world, terrain, wx, wz, &q)) {
                    continue;
                }

                float d = fabsf(q - ((const float*)c.data)[z * c.width + x]);
                worst = d > worst ? d : worst;
                checked ++;
            }
        }
    }

    printf("%d texels checked on %d tiles with modifiers, worst %g\n", checked, modified,
        (double)worst);
    test_assert(checked > 0);
    test_assert(modified > 0);
    test_assert(worst <= 1e-3f);

    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_int(stats.count.errors, 0);
    ecs_fini(world);
}

void TerrainModifier_sculpt_raise(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 64, .height = 48, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/modifiers.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "terrain_mods.plane");
    test_assert(terrain != 0);
    ecs_entity_t carve = ecs_entity(world, { .name = "carve", .parent = terrain });
    ecs_set(world, carve, TerrainModifier, {.op = ModifierSculpt, .strength = 1});

    int32_t frame;
    bool ready = false;
    for (frame = 0; frame < 600 && !ready; frame ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        ready = box_terrain_resident(world, terrain, 0, 0, 24, 24);
    }

    test_bool(ready, true);
    test_assert(ecs_script_run(world, "raise", "const r = box.terrain.sculpt_raise("
        "terrain_mods.plane.carve, 10, 10, 4, 2)\n"
        "const s = box.terrain.sculpt_raise(terrain_mods.plane.carve, 31.5, 10, 4, -1)", NULL)
        == 0);

    const double points[][3] = {
        { 10, 10, 4.5 }, { 12, 10, 4.125 }, { 10, 7, 2.5 + 2 * 0.1914 }, { 15, 10, 3.75 },
        { 31.5, 10, 6.875 }, { 32, 10, 8 - 0.96899 }, { 33.5, 10, 8.375 - 0.5625 },
        { 36, 10, 9 }
    };
    int32_t i, count = (int32_t)(sizeof(points) / sizeof(points[0]));
    float h = 0;
    ready = false;
    for (frame = 0; frame < 600 && !ready; frame ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        ready = box_terrain_height(world, terrain, 10, 10, &h) && fabsf(h - 4.5f) < 1e-2f;
    }

    test_bool(ready, true);
    for (frame = 0; frame < 10; frame ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    for (i = 0; i < count; i ++) {
        test_bool(box_terrain_height(world, terrain, points[i][0], points[i][1], &h), true);
        if (fabs((double)h - points[i][2]) > 1e-2) {
            printf("at %g, %g: %g, expected %g\n", points[i][0], points[i][1], (double)h,
                points[i][2]);
        }

        test_assert(fabs((double)h - points[i][2]) <= 1e-2);
    }

    test_assert(ecs_script_run(world, "again", "const r = box.terrain.sculpt_raise("
        "terrain_mods.plane.carve, 10, 10, 4, 2)", NULL) == 0);
    ready = false;
    for (frame = 0; frame < 600 && !ready; frame ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        ready = box_terrain_height(world, terrain, 10, 10, &h) && fabsf(h - 6.5f) < 1e-2f;
    }

    test_bool(ready, true);

    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_int(stats.count.errors, 0);
    ecs_fini(world);
}

void TerrainModifier_programs_independent_of_count(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 64, .height = 48, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/modifier_programs.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "terrain_programs.land");
    test_assert(terrain != 0);

    int32_t frame, i;
    bool ready = false;
    for (frame = 0; frame < 900 && !ready; frame ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        ready = box_terrain_resident(world, terrain, -64, -64, 64, 64);
    }

    test_bool(ready, true);
    for (frame = 0; frame < 120; frame ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    box_render_gpu_stats_t before;
    test_bool(box_render_gpu_stats(world, &before), true);
    test_assert(before.gauge.texture_graph_programs > 0);

    for (i = 0; i < 32; i ++) {
        ecs_entity_t e = ecs_new_w_pair(world, EcsChildOf, terrain);
        float x = -60.0f + (float)(i % 6) * 22.0f, z = -60.0f + (float)(i / 6) * 22.0f;
        TerrainModifier m = { .falloff = 2.0f + (float)(i % 3), .strength = 1.0f };
        ecs_set(world, e, Position, {x, 1.0f + (float)(i % 5), z});
        if (i % 4 == 3) {
            Path3D *line = ecs_ensure(world, e, Path3D);
            line->start[0] = x - 10.0f;
            line->start[1] = 1.0f;
            line->start[2] = z;
            PathSegment3D *seg = ecs_vec_append_t(NULL, &line->segments, PathSegment3D);
            ecs_os_memset_t(seg, 0, PathSegment3D);
            seg->kind = PathLine;
            seg->end[0] = x + 10.0f;
            seg->end[1] = 5.0f;
            seg->end[2] = z + 8.0f;
            ecs_modified(world, e, Path3D);
            m.width = 5.0f;
            m.target = TargetPath;
            m.bank = i % 8 == 3 ? 35.0f : 0.0f;
        } else if (i % 4 == 1) {
            ecs_set(world, e, Ellipse, {.radius = {9, 7}});
            m.op = ModifierAdd;
            m.height = i % 8 == 1 ? 2.5f : -1.5f;
            m.bank = i % 8 == 1 ? 30.0f : 0.0f;
        } else {
            ecs_set(world, e, Rectangle, {.size = {16, 12}});
            m.limit = (TerrainModifierLimit)(i % 3);
            m.edge_noise.amplitude = i % 4 == 2 ? 1.5f : 0.0f;
            m.edge_noise.scale = 6.0f;
            m.edge_noise.seed = i;
        }

        ecs_set_ptr(world, e, TerrainModifier, &m);
    }

    for (frame = 0; frame < 240; frame ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    test_bool(box_terrain_resident(world, terrain, -64, -64, 64, 64), true);
    box_render_gpu_stats_t after;
    test_bool(box_render_gpu_stats(world, &after), true);
    if (after.gauge.texture_graph_programs > before.gauge.texture_graph_programs) {
        printf("programs: %d with 3 modifiers, %d with 35\n",
            before.gauge.texture_graph_programs, after.gauge.texture_graph_programs);
    }

    test_assert(after.gauge.texture_graph_programs <= before.gauge.texture_graph_programs);
    test_int(after.count.errors, 0);
    ecs_fini(world);
}

void TerrainModifier_region_perimeter_grade(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 64, .height = 48, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/world/pcg_templates.flecs");
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    test_int(ecs_script_run(world, "perimeter",
        "using box.terrain\nusing box.texture\n"
        "sheet { box.world.WorldFocus\n box.transform.Position: {}\n flat { nodes.Constant: {value: {0,0,0,0}} }\n"
        "  Terrain: {height: flat, query_only: true, query_spacing: 0.25, query_radius: 20, extent: 32, tile_size: 8, resolution: 33}\n"
        "  channel { Rectangle: {size: {32, 1}}; TerrainModifier: {op: ModifierAdd, height: -2, strength: 1} } }",
        NULL), 0);
    ecs_entity_t terrain = ecs_lookup(world, "sheet");
    ecs_entity_t panel = ecs_lookup(world, "sheet.panel"), type = ecs_lookup(world, "Panel");
    bool ready = false;
    float center = 0;
    for (int i = 0; i < 180 && !ready; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        ready = box_terrain_resident(world, terrain, 7, -2, 13, 2) &&
            box_terrain_height(world, terrain, 10, 0, &center) && center == -2;
    }
    test_assert(ready);
    ecs_progress(world, 1.0f / 60.0f);
    test_flt(((const PcgRegion*)ecs_get_id(world, panel, type))->grade, 0);
    ecs_set(world, ecs_lookup(world, "sheet.channel"), Rectangle, {.size = {32, 12}});
    for (int i = 0; i < 180; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        if (((const PcgRegion*)ecs_get_id(world, panel, type))->grade == -2) {
            break;
        }
    }
    test_flt(((const PcgRegion*)ecs_get_id(world, panel, type))->grade, -2);
    ecs_fini(world);
}

void TerrainModifier_river_uses_cached_heights(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    char *path = box_app_locate("etc/scenes/pcg-medieval/bench-river.flecs");
    test_assert(path != NULL);
    ecs_entity_t scene = ecs_script(world, {
        .entity = ecs_entity(world, {.name = "study"}), .filename = path
    });
    ecs_os_free(path);
    test_assert(ecs_get(world, scene, EcsScript)->error == NULL);
    ecs_entity_t terrain = ecs_lookup(world, "ground");
    ecs_entity_t river = ecs_lookup(world, "ground.village.river_1");
    ecs_entity_t camera = ecs_lookup(world, "camera");
    ecs_entity_t window = ecs_lookup(world, "window");
    test_assert(terrain && river && camera && window);
    ecs_set(world, window, Surface, {.width = 256, .height = 144, .resolution_scale = 1});

    box_render_gpu_stats_t stats[5] = {0};
    int32_t reshapes[5] = {0};
    for (int phase = 0; phase < 5; phase ++) {
        if (phase == 3) {
            TerrainModifier *cut = ecs_get_mut(world, river, TerrainModifier);
            test_assert(cut != NULL);
            cut->strength = 0.5f;
            ecs_modified(world, river, TerrainModifier);
        }

        int frames = phase == 0 ? 220 : phase == 3 ? 60 : 16;
        for (int i = 0; i < frames; i ++) {
            if (phase == 2) {
                ecs_get_mut(world, camera, Camera)->ortho_height = 108 - i * 2;
                ecs_modified(world, camera, Camera);
                ecs_get_mut(world, camera, Position)->x += 0.25;
                ecs_modified(world, camera, Position);
            }

            ecs_progress(world, 1.0f / 60.0f);
            box_render_sync(world);
        }

        int32_t count = 0;
        box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
        test_assert(count > 0);
        for (int i = 0; i < count; i ++) {
            reshapes[phase] += tiles[i]->reshapes;
        }

        test_bool(box_render_gpu_stats(world, &stats[phase]), true);
        test_int(stats[phase].count.errors, 0);
        printf("phase %d: %d tiles, %d reshapes, %lld dispatches, %lld scans\n",
            phase, count, reshapes[phase], (long long)stats[phase].count.texture_graph_dispatches,
            (long long)stats[phase].count.terrain_height_scans);
    }

    test_assert(stats[0].count.texture_graph_dispatches > 0);
    for (int i = 1; i < 5; i ++) {
        const box_render_gpu_counters_t *prev = &stats[i - 1].count;
        const box_render_gpu_counters_t *now = &stats[i].count;
        if (i == 3) {
            test_assert(reshapes[i] > reshapes[i - 1]);
            test_assert(now->texture_graph_dispatches > prev->texture_graph_dispatches);
        } else {
            test_int(reshapes[i], reshapes[i - 1]);
            test_int(now->texture_graph_dispatches, prev->texture_graph_dispatches);
            test_int(now->terrain_height_scans, prev->terrain_height_scans);
        }
    }
    ecs_fini(world);
}

void TerrainModifier_probe_follows_stack(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_set(world, ecs_new(world), Surface, {.width = 64, .height = 48, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/modifiers.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_entity_t land = ecs_lookup(world, "terrain_mods.plane");
    ecs_entity_t flat = ecs_lookup(world, "terrain_mods.plane.flat");
    ecs_entity_t square = ecs_lookup(world, "terrain_mods.plane.square");
    float y[] = {3, 6, 6, 5};
    for (int phase = 0; phase < 4; phase ++) {
        ecs_set(world, flat, Position, {30, y[phase], 30});
        ecs_get_mut(world, flat, TerrainModifier)->priority = phase - 5;
        ecs_modified(world, flat, TerrainModifier);
        bool done = false;
        for (int i = 0; i < 120 && !done; i ++) {
            ecs_progress(world, 1.0f / 60);
            box_render_sync(world);
            box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, land);
            const TerrainModifierStatus *s = ecs_get(world, square, TerrainModifierStatus);
            if (i >= 3 && s && s->resolved && !mods->probing && fabsf(s->target - y[phase]) < 1e-4f) {
                for (int k = 0; k < ecs_vec_count(&mods->list); k ++) {
                    const box_terrain_modifier_t *m = *ecs_vec_get_t(&mods->list,
                        box_terrain_modifier_t*, k);
                    if (m->entity == square) {
                        test_int(ecs_vec_count(&m->probes), 1);
                        const box_terrain_probe_t *probe = ecs_vec_first(&m->probes);
                        test_assert(probe->known && probe->chain && probe->chain->direct);
                        test_assert(!ecs_has(world, probe->chain->texture, TextureGraph));
                        done = true;
                    }
                }
            }
        }
        test_assert(done);
    }
    ecs_fini(world);
}
