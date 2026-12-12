/**
 * @file PcgRegions.c
 * @brief pcg regions and stages: lots along a road that do not overlap and face it, Split,
 * Inset, Band and Along on them, and the layout stage whose grades and stamps are resolved on the
 * authored heights before the dressing reads the final ground, on a terrain whose readbacks the
 * tests store themselves.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "texture.h"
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


void PcgRegions_layout_reads_authored_heights(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_regions.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {0, 10, 0});
    ecs_add_id(world, focus, WorldFocus);
    ecs_entity_t height = ecs_new(world);
    ecs_set(world, height, TexConstant, {.value = {0, 0, 0, 0}});
    ecs_entity_t terrain = ecs_entity(world, { .name = "rg_land" });
    ecs_set(world, terrain, Terrain, {.height = height, .tile_size = 16, .resolution = 17,
        .levels = 2, .budget = 1000, .query_spacing = 0.5f, .query_radius = 60});
    ecs_entity_t area = ecs_entity(world, { .name = "town", .parent = terrain });
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{60, 60}});
    ecs_set(world, area, PcgArea, {
        .rule = ecs_lookup(world, "RgLowStreet"), .seed = 3, .ground = terrain, .chunk = 16 });
    box_textures_t *textures = box_textures_get(world);
    ecs_entity_t house = ecs_lookup(world, "RgHouse");
    int32_t f, i, k, t, x, z, count;
    for (f = 0; f < 40; f ++) {
        box_terrain_query_tile_t *const *tiles = box_terrain_query_tiles(world, terrain, &count);
        ecs_iter_t rit = ecs_each(world, TextureReadback);
        while (ecs_each_next(&rit)) {
            for (i = 0; i < rit.count; i ++) {
                ecs_entity_t tex = rit.entities[i];
                const TextureGraph *g = ecs_get(world, tex, TextureGraph);
                const TextureStatus *st = ecs_get(world, tex, TextureStatus);
                box_texture_copy_t copy;
                bool final = false;
                if (!g || !st || st->state != LoadReady || !st->revision ||
                    g->format != GraphFloat || g->width < 2 || g->height < 2 ||
                    (box_texture_readback(world, tex, &copy) &&
                        copy.revision >= st->revision))
                {
                    continue;
                }

                for (t = 0; t < count; t ++) {
                    final |= tiles[t]->heights == tex;
                }

                float *data = ecs_os_malloc_n(float, g->width * g->height);
                for (z = 0; z < g->height; z ++) {
                    for (x = 0; x < g->width; x ++) {
                        double wx = g->window.x + (double)x * g->window.width /
                            (double)(g->width - 1);
                        double wz = g->window.z + (double)z * g->window.depth /
                            (double)(g->height - 1);
                        double h = 1.0;
                        ecs_iter_t cit = ecs_children(world, area);
                        while (final && ecs_children_next(&cit)) {
                            for (k = 0; k < cit.count; k ++) {
                                ecs_entity_t c = cit.entities[k];
                                const TerrainModifier *m = ecs_get(world, c, TerrainModifier);
                                const Rectangle *rc = ecs_get(world, c, Rectangle);
                                const Position *cp = ecs_get(world, c, Position);
                                const Rotation *cr = ecs_get(world, c, Rotation);
                                const TerrainModifierStatus *ms =
                                    ecs_get(world, c, TerrainModifierStatus);
                                if (!m || !rc || !cp || !cr) {
                                    continue;
                                }

                                double dx = wx - cp->x, dz = wz - cp->z;
                                double cy = cos(cr->y), sy = sin(cr->y);
                                double lx = dx * cy - dz * sy, lz = dx * sy + dz * cy;
                                if (fabs(lx) > 0.5 * rc->size[0] ||
                                    fabs(lz) > 0.5 * rc->size[1])
                                {
                                    continue;
                                }

                                if (m->op == ModifierAdd) {
                                    h += m->height;
                                } else if (ms && ms->resolved) {
                                    h = ms->target + m->height;
                                }
                            }
                        }

                        data[z * g->width + x] = (float)h;
                    }
                }

                box_texture_readback_store(textures, box_texture_readback_get(textures, tex),
                    data, g->width, g->height, ReadbackR32Float, (uint32_t)st->revision, 0);
            }
        }

        ecs_progress(world, 0);
    }

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_bool(s->invalid, false);
    test_int(s->pending, 0);
    test_bool(s->layout, true);
    test_assert(s->modifiers >= 6);
    test_int(s->areas, 0);
    int32_t houses = 0, mods = 0;
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            if (ecs_has(world, e, TerrainModifier)) {
                test_assert(ecs_has_id(world, e, PcgPlaced));
                mods ++;
            } else if (box_pcg_instance_id(world, e)) {
                test_assert(ecs_has_pair(world, e, EcsIsA, house));
                test_flt(ecs_get(world, e, Position)->y, 6.0);
                houses ++;
            }
        }
    }

    test_int(mods, s->modifiers);
    test_int(houses, s->modifiers);
    test_int(houses, s->instances);
    ecs_fini(world);
}


void PcgRegions_grades_resolved_before_dressing(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_regions.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {0, 10, 0});
    ecs_add_id(world, focus, WorldFocus);
    ecs_entity_t height = ecs_new(world);
    ecs_set(world, height, TexConstant, {.value = {0, 0, 0, 0}});
    ecs_entity_t terrain = ecs_entity(world, { .name = "rg_land" });
    ecs_set(world, terrain, Terrain, {.height = height, .tile_size = 16, .resolution = 17,
        .levels = 2, .budget = 1000, .query_spacing = 0.5f, .query_radius = 60});
    ecs_entity_t area = ecs_entity(world, { .name = "town", .parent = terrain });
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{60, 60}});
    ecs_set(world, area, PcgArea, {
        .rule = ecs_lookup(world, "RgLevelStreet"), .seed = 3, .ground = terrain, .chunk = 16 });
    box_textures_t *textures = box_textures_get(world);
    ecs_entity_t house = ecs_lookup(world, "RgHouse");
    int32_t f, i, k, t, x, z, count;
    int32_t unresolved_frames = 0;
    for (f = 0; f < 40; f ++) {
        box_terrain_query_tile_t *const *tiles = box_terrain_query_tiles(world, terrain, &count);
        ecs_iter_t rit = ecs_each(world, TextureReadback);
        while (ecs_each_next(&rit)) {
            for (i = 0; i < rit.count; i ++) {
                ecs_entity_t tex = rit.entities[i];
                const TextureGraph *g = ecs_get(world, tex, TextureGraph);
                const TextureStatus *st = ecs_get(world, tex, TextureStatus);
                box_texture_copy_t copy;
                bool final = false;
                if (!g || !st || st->state != LoadReady || !st->revision ||
                    g->format != GraphFloat || g->width < 2 || g->height < 2 ||
                    (box_texture_readback(world, tex, &copy) &&
                        copy.revision >= st->revision))
                {
                    continue;
                }

                for (t = 0; t < count; t ++) {
                    final |= tiles[t]->heights == tex;
                }

                if (!final && g->width <= 3 && f < 10) {
                    continue;
                }

                float *data = ecs_os_malloc_n(float, g->width * g->height);
                for (z = 0; z < g->height; z ++) {
                    for (x = 0; x < g->width; x ++) {
                        double wx = g->window.x + (double)x * g->window.width /
                            (double)(g->width - 1);
                        double wz = g->window.z + (double)z * g->window.depth /
                            (double)(g->height - 1);
                        double h = 2.0;
                        ecs_iter_t cit = ecs_children(world, area);
                        while (final && ecs_children_next(&cit)) {
                            for (k = 0; k < cit.count; k ++) {
                                ecs_entity_t c = cit.entities[k];
                                const TerrainModifier *m = ecs_get(world, c, TerrainModifier);
                                const Rectangle *rc = ecs_get(world, c, Rectangle);
                                const Position *cp = ecs_get(world, c, Position);
                                const Rotation *cr = ecs_get(world, c, Rotation);
                                const TerrainModifierStatus *ms =
                                    ecs_get(world, c, TerrainModifierStatus);
                                if (!m || !rc || !cp || !cr) {
                                    continue;
                                }

                                double dx = wx - cp->x, dz = wz - cp->z;
                                double cy = cos(cr->y), sy = sin(cr->y);
                                double lx = dx * cy - dz * sy, lz = dx * sy + dz * cy;
                                if (fabs(lx) > 0.5 * rc->size[0] ||
                                    fabs(lz) > 0.5 * rc->size[1])
                                {
                                    continue;
                                }

                                if (m->op == ModifierAdd) {
                                    h += m->height;
                                } else if (ms && ms->resolved) {
                                    h = ms->target + m->height;
                                }
                            }
                        }

                        data[z * g->width + x] = (float)h;
                    }
                }

                box_texture_readback_store(textures, box_texture_readback_get(textures, tex),
                    data, g->width, g->height, ReadbackR32Float, (uint32_t)st->revision, 0);
            }
        }

        const PcgStatus *ps = ecs_get(world, area, PcgStatus);
        int32_t unresolved = 0;
        ecs_iter_t uit = ecs_children(world, area);
        while (ps && ecs_children_next(&uit)) {
            for (k = 0; k < uit.count; k ++) {
                const TerrainModifierStatus *ms =
                    ecs_get(world, uit.entities[k], TerrainModifierStatus);
                unresolved += ecs_has(world, uit.entities[k], TerrainModifier) &&
                    (!ms || !ms->resolved);
            }
        }

        if (unresolved) {
            unresolved_frames ++;
            test_int(ps->instances, 0);
            test_bool(ps->layout, false);
        }

        ecs_progress(world, 0);
    }

    test_assert(unresolved_frames >= 5);
    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_bool(s->invalid, false);
    test_int(s->pending, 0);
    test_bool(s->layout, true);
    test_assert(s->modifiers >= 6);
    int32_t houses = 0;
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            const TerrainModifierStatus *ms = ecs_get(world, e, TerrainModifierStatus);
            if (ecs_has(world, e, TerrainModifier)) {
                test_assert(ms != NULL);
                test_bool(ms->resolved, true);
                test_flt(ms->target, 2.0);
            } else if (box_pcg_instance_id(world, e)) {
                test_flt(ecs_get(world, e, Position)->y, 2.5);
                houses ++;
            }
        }
    }

    test_int(houses, s->modifiers);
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


void PcgRegions_houses_on_graded_height(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_regions.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {0, 10, 0});
    ecs_add_id(world, focus, WorldFocus);
    ecs_entity_t height = ecs_new(world);
    ecs_set(world, height, TexConstant, {.value = {0, 0, 0, 0}});
    ecs_entity_t terrain = ecs_entity(world, { .name = "rg_land" });
    ecs_set(world, terrain, Terrain, {.height = height, .tile_size = 16, .resolution = 17,
        .levels = 2, .budget = 1000, .query_spacing = 0.5f, .query_radius = 60});
    ecs_entity_t area = ecs_entity(world, { .name = "town", .parent = terrain });
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{60, 60}});
    ecs_set(world, area, PcgArea, {
        .rule = ecs_lookup(world, "RgFlatStreet"), .seed = 3, .ground = terrain, .chunk = 16 });
    box_textures_t *textures = box_textures_get(world);
    ecs_entity_t house = ecs_lookup(world, "RgHouse");
    int32_t f, i, k, t, x, z, count;
    for (f = 0; f < 40; f ++) {
        box_terrain_query_tile_t *const *tiles = box_terrain_query_tiles(world, terrain, &count);
        ecs_iter_t rit = ecs_each(world, TextureReadback);
        while (ecs_each_next(&rit)) {
            for (i = 0; i < rit.count; i ++) {
                ecs_entity_t tex = rit.entities[i];
                const TextureGraph *g = ecs_get(world, tex, TextureGraph);
                const TextureStatus *st = ecs_get(world, tex, TextureStatus);
                box_texture_copy_t copy;
                bool final = false;
                if (!g || !st || st->state != LoadReady || !st->revision ||
                    g->format != GraphFloat || g->width < 2 || g->height < 2 ||
                    (box_texture_readback(world, tex, &copy) &&
                        copy.revision >= st->revision))
                {
                    continue;
                }

                for (t = 0; t < count; t ++) {
                    final |= tiles[t]->heights == tex;
                }

                float *data = ecs_os_malloc_n(float, g->width * g->height);
                for (z = 0; z < g->height; z ++) {
                    for (x = 0; x < g->width; x ++) {
                        double wx = g->window.x + (double)x * g->window.width /
                            (double)(g->width - 1);
                        double wz = g->window.z + (double)z * g->window.depth /
                            (double)(g->height - 1);
                        double h = 0.05 * wx - 0.03 * wz;
                        ecs_iter_t cit = ecs_children(world, area);
                        while (final && ecs_children_next(&cit)) {
                            for (k = 0; k < cit.count; k ++) {
                                ecs_entity_t c = cit.entities[k];
                                const TerrainModifier *m = ecs_get(world, c, TerrainModifier);
                                const Rectangle *rc = ecs_get(world, c, Rectangle);
                                const Position *cp = ecs_get(world, c, Position);
                                const Rotation *cr = ecs_get(world, c, Rotation);
                                const TerrainModifierStatus *ms =
                                    ecs_get(world, c, TerrainModifierStatus);
                                if (!m || !rc || !cp || !cr) {
                                    continue;
                                }

                                double dx = wx - cp->x, dz = wz - cp->z;
                                double cy = cos(cr->y), sy = sin(cr->y);
                                double lx = dx * cy - dz * sy, lz = dx * sy + dz * cy;
                                if (fabs(lx) > 0.5 * rc->size[0] ||
                                    fabs(lz) > 0.5 * rc->size[1])
                                {
                                    continue;
                                }

                                if (m->op == ModifierAdd) {
                                    h += m->height;
                                } else if (ms && ms->resolved) {
                                    h = ms->target + m->height;
                                }
                            }
                        }

                        data[z * g->width + x] = (float)h;
                    }
                }

                box_texture_readback_store(textures, box_texture_readback_get(textures, tex),
                    data, g->width, g->height, ReadbackR32Float, (uint32_t)st->revision, 0);
            }
        }

        ecs_progress(world, 0);
    }

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_bool(s->invalid, false);
    test_int(s->pending, 0);
    test_assert(s->modifiers >= 6);
    int32_t houses = 0, emitted = 0;
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            if (box_pcg_instance_id(world, e) && ecs_has_pair(world, e, EcsIsA, house)) {
                test_flt(ecs_get(world, e, Position)->y, 3.0);
                houses ++;
            }
        }
    }

    const box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, terrain);
    box_terrain_modifier_t **list = ecs_vec_first(&mods->list);
    for (i = 0; i < ecs_vec_count(&mods->list); i ++) {
        test_assert(ecs_get_parent(world, list[i]->entity) == area);
        test_bool(list[i]->emitted, true);
        emitted ++;
    }

    test_int(houses, s->modifiers);
    test_int(emitted, s->modifiers);
    ecs_fini(world);
}


void PcgRegions_split_stamps_yards(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_regions.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {0, 10, 0});
    ecs_add_id(world, focus, WorldFocus);
    ecs_entity_t height = ecs_new(world);
    ecs_set(world, height, TexConstant, {.value = {0, 0, 0, 0}});
    ecs_entity_t terrain = ecs_entity(world, { .name = "rg_land" });
    ecs_set(world, terrain, Terrain, {.height = height, .tile_size = 16, .resolution = 17,
        .levels = 2, .budget = 1000, .query_spacing = 0.5f, .query_radius = 60});
    ecs_entity_t area = ecs_entity(world, { .name = "town", .parent = terrain });
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{60, 60}});
    ecs_set(world, area, PcgArea, {
        .rule = ecs_lookup(world, "RgYardStreet"), .seed = 3, .ground = terrain, .chunk = 16 });
    box_textures_t *textures = box_textures_get(world);
    ecs_entity_t house = ecs_lookup(world, "RgHouse");
    int32_t f, i, k, t, x, z, count;
    ecs_entity_t shrub = ecs_lookup(world, "RgShrub");
    ecs_entity_t yard = ecs_lookup(world, "rg_yard");
    for (f = 0; f < 40; f ++) {
        box_terrain_query_tile_t *const *tiles = box_terrain_query_tiles(world, terrain, &count);
        ecs_iter_t rit = ecs_each(world, TextureReadback);
        while (ecs_each_next(&rit)) {
            for (i = 0; i < rit.count; i ++) {
                ecs_entity_t tex = rit.entities[i];
                const TextureGraph *g = ecs_get(world, tex, TextureGraph);
                const TextureStatus *st = ecs_get(world, tex, TextureStatus);
                box_texture_copy_t copy;
                bool final = false;
                if (!g || !st || st->state != LoadReady || !st->revision ||
                    g->format != GraphFloat || g->width < 2 || g->height < 2 ||
                    (box_texture_readback(world, tex, &copy) &&
                        copy.revision >= st->revision))
                {
                    continue;
                }

                for (t = 0; t < count; t ++) {
                    final |= tiles[t]->heights == tex;
                }

                float *data = ecs_os_malloc_n(float, g->width * g->height);
                for (z = 0; z < g->height; z ++) {
                    for (x = 0; x < g->width; x ++) {
                        double wx = g->window.x + (double)x * g->window.width /
                            (double)(g->width - 1);
                        double wz = g->window.z + (double)z * g->window.depth /
                            (double)(g->height - 1);
                        double h = 0.0;
                        ecs_iter_t cit = ecs_children(world, area);
                        while (final && ecs_children_next(&cit)) {
                            for (k = 0; k < cit.count; k ++) {
                                ecs_entity_t c = cit.entities[k];
                                const TerrainModifier *m = ecs_get(world, c, TerrainModifier);
                                const Rectangle *rc = ecs_get(world, c, Rectangle);
                                const Position *cp = ecs_get(world, c, Position);
                                const Rotation *cr = ecs_get(world, c, Rotation);
                                const TerrainModifierStatus *ms =
                                    ecs_get(world, c, TerrainModifierStatus);
                                if (!m || !rc || !cp || !cr) {
                                    continue;
                                }

                                double dx = wx - cp->x, dz = wz - cp->z;
                                double cy = cos(cr->y), sy = sin(cr->y);
                                double lx = dx * cy - dz * sy, lz = dx * sy + dz * cy;
                                if (fabs(lx) > 0.5 * rc->size[0] ||
                                    fabs(lz) > 0.5 * rc->size[1])
                                {
                                    continue;
                                }

                                if (m->op == ModifierAdd) {
                                    h += m->height;
                                } else if (ms && ms->resolved) {
                                    h = ms->target + m->height;
                                }
                            }
                        }

                        data[z * g->width + x] = (float)h;
                    }
                }

                box_texture_readback_store(textures, box_texture_readback_get(textures, tex),
                    data, g->width, g->height, ReadbackR32Float, (uint32_t)st->revision, 0);
            }
        }

        ecs_progress(world, 0);
    }

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_bool(s->invalid, false);
    test_int(s->pending, 0);
    test_int(s->modifiers, 0);
    test_assert(s->areas >= 6);
    int32_t houses = 0, shrubs = 0, yards = 0;
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            const TerrainArea *ta = ecs_get(world, e, TerrainArea);
            const Position *p = ecs_get(world, e, Position);
            if (ta) {
                test_assert(ta->biome == yard);
                test_flt(ta->opacity, 1.0);
                test_assert(fabs(p->z) > 13);
                yards ++;
            } else if (box_pcg_instance_id(world, e) && ecs_has_pair(world, e, EcsIsA, house)) {
                test_assert(fabs(fabs(p->z) - 9.0) < 1e-3);
                houses ++;
            } else if (box_pcg_instance_id(world, e) && ecs_has_pair(world, e, EcsIsA, shrub)) {
                test_assert(fabs(p->z) >= 14 - 1e-3);
                shrubs ++;
            }
        }
    }

    test_int(yards, s->areas);
    test_int(houses, s->areas);
    test_assert(shrubs > houses);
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
