/**
 * @file TerrainModifier.c
 * @brief Tests for the height modifiers of a Terrain: the order of their stack, the tiles an
 * edit of a modifier dirties, and how their targets resolve.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "../../../../src/posix.h"
#include <box_render_null.h>
#include "render.h"
#include "modifier.h"
#include "texture.h"

void TerrainModifier_stack_order(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 20, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_add_id(world, camera, WorldFocus);
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t height = ecs_new(world);
    ecs_set(world, height, TexConstant, {.value = {0, 0, 0, 0}});
    ecs_entity_t terrain = ecs_entity(world, { .name = "land" });
    ecs_set(world, terrain, Terrain, {.height = height, .tile_size = 16, .resolution = 17,
        .levels = 2, .lod_distance = 48, .budget = 1000});

    ecs_entity_t town = ecs_entity(world, { .name = "town", .parent = terrain });
    ecs_set(world, town, Rectangle, {.size = {20, 20}});
    ecs_set(world, town, TerrainModifier, {.op = ModifierAdd, .height = 1, .strength = 1});
    ecs_entity_t market = ecs_entity(world, { .name = "market", .parent = town });
    ecs_set(world, market, Ellipse, {.radius = {4, 4}});
    ecs_set(world, market, TerrainModifier, {.op = ModifierAdd, .height = 1, .strength = 1,
        .priority = -5});
    ecs_entity_t well = ecs_entity(world, { .name = "well", .parent = market });
    ecs_set(world, well, Ellipse, {.radius = {1, 1}});
    ecs_set(world, well, TerrainModifier, {.op = ModifierAdd, .height = -1, .strength = 1});
    ecs_entity_t farm = ecs_entity(world, { .name = "farm", .parent = terrain });
    ecs_set(world, farm, Rectangle, {.size = {10, 10}});
    ecs_set(world, farm, TerrainModifier, {.op = ModifierAdd, .height = 1, .strength = 1});
    ecs_entity_t road = ecs_entity(world, { .name = "road", .parent = terrain });
    ecs_set(world, road, Rectangle, {.size = {30, 2}});
    ecs_set(world, road, TerrainModifier, {.op = ModifierAdd, .height = 1, .strength = 1,
        .priority = 1});
    ecs_entity_t meadow = ecs_entity(world, { .name = "meadow", .parent = terrain });
    ecs_set(world, meadow, Rectangle, {.size = {40, 40}});
    ecs_set(world, meadow, TerrainModifier, {.op = ModifierAdd, .height = 1, .strength = 1,
        .priority = -1});
    ecs_entity_t hidden = ecs_entity(world, { .name = "hidden", .parent = terrain });
    ecs_set(world, hidden, Rectangle, {.size = {10, 10}});
    ecs_set(world, hidden, TerrainModifier, {.op = ModifierAdd, .height = 1, .strength = 1});
    ecs_enable(world, hidden, false);
    ecs_entity_t pile = ecs_entity(world, { .name = "pile", .parent = terrain });
    ecs_set(world, pile, Rectangle, {.size = {4, 4}});
    ecs_set(world, pile, TerrainModifier, {.op = ModifierAdd, .height = 1, .strength = 1,
        .priority = 100});
    ecs_entity_t heap = ecs_entity(world, { .name = "heap", .parent = terrain });
    ecs_set(world, heap, Rectangle, {.size = {4, 4}});
    ecs_set(world, heap, TerrainModifier, {.op = ModifierAdd, .height = 1, .strength = 1});
    ecs_progress(world, 0);
    ecs_entity_t emitted[] = { heap, pile };
    box_terrain_modifiers_emit(world, terrain, emitted, 2);
    ecs_progress(world, 0);

    const box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, terrain);
    test_assert(mods != NULL);
    ecs_entity_t expect[] = { meadow, farm, town, market, well, road, heap, pile };
    test_int(ecs_vec_count(&mods->list), 8);
    box_terrain_modifier_t **list = ecs_vec_first(&mods->list);
    int32_t i, k, count = 0, checked = 0;
    for (i = 0; i < 8; i ++) {
        test_assert(list[i]->entity == expect[i]);
        test_bool(list[i]->drawn, true);
        test_bool(list[i]->emitted, i >= 6);
    }

    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    for (i = 0; i < count; i ++) {
        if (tiles[i]->shape.level != 0 || tiles[i]->shape.ix != 0 || tiles[i]->shape.iz != 0) {
            continue;
        }

        const box_terrain_chain_t *chain = tiles[i]->chains[0];
        test_assert(chain != NULL);
        test_int(chain->count, 8);
        for (k = 0; k < 8; k ++) {
            test_assert(chain->modifiers[k] == expect[k]);
        }

        const TextureGraph *g = ecs_get(world, tiles[i]->shape.texture, TextureGraph);
        test_assert(g->output == chain->output);
        checked ++;
    }

    test_int(checked, 1);

    ecs_set(world, farm, TerrainModifier, {.op = ModifierAdd, .height = 1, .strength = 1,
        .priority = 2});
    ecs_progress(world, 0);
    ecs_entity_t moved[] = { meadow, town, market, well, road, farm, heap, pile };
    list = ecs_vec_first(&mods->list);
    for (i = 0; i < 8; i ++) {
        test_assert(list[i]->entity == moved[i]);
    }

    ecs_fini(world);
    box_render_null_free(null);
}

void TerrainModifier_dirty_tiles(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 20, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_add_id(world, camera, WorldFocus);
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t height = ecs_new(world);
    ecs_set(world, height, TexConstant, {.value = {0, 0, 0, 0}});
    ecs_entity_t terrain = ecs_new(world);
    ecs_set(world, terrain, Terrain, {.height = height, .tile_size = 16, .resolution = 17,
        .levels = 2, .lod_distance = 48, .budget = 1000});
    ecs_entity_t mound = ecs_new_w_pair(world, EcsChildOf, terrain);
    ecs_set(world, mound, Position, {8, 0, 8});
    ecs_set(world, mound, Rectangle, {.size = {4, 4}});
    ecs_set(world, mound, TerrainModifier, {.op = ModifierAdd, .height = 2, .falloff = 1,
        .strength = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    int32_t dirty = -1, count = 0, qcount = 0, i, k, before[1024], qbefore[1024];
    test_assert(box_terrain_modifier_dirty(world, terrain, &dirty) == NULL);
    test_int(dirty, 0);
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    test_assert(count > 0 && count <= 1024);
    for (i = 0; i < count; i ++) {
        before[i] = tiles[i]->reshapes;
    }

    box_terrain_query_tile_t *const *qtiles = box_terrain_query_tiles(world, terrain, &qcount);
    test_assert(qcount > 0 && qcount <= 1024);
    for (i = 0; i < qcount; i ++) {
        qbefore[i] = qtiles[i]->reshapes;
    }

    ecs_set(world, mound, Position, {40, 0, 8});
    ecs_progress(world, 0);
    const double *r = box_terrain_modifier_dirty(world, terrain, &dirty);
    test_int(dirty, 2);
    double expect[8] = { 2, 2, 14, 14, 34, 2, 46, 14 };
    for (i = 0; i < 8; i ++) {
        test_assert(fabs(r[i] - expect[i]) < 1e-4);
    }

    const TerrainTiles *tt = ecs_get(world, terrain, TerrainTiles);
    int32_t touched = 0, untouched = 0, n = 0;
    tiles = box_terrain_tiles(world, terrain, &n);
    test_int(n, count);
    for (i = 0; i < count; i ++) {
        const TerrainTile *s = &tiles[i]->shape;
        double w[4];
        bool hit = false;
        box_terrain_tile_reach(&tt->tiles->settings, s->level, s->ix, s->iz, w);
        for (k = 0; k < 2; k ++) {
            const double *e = &expect[k * 4];
            hit |= !(e[0] > w[2] || e[2] < w[0] || e[1] > w[3] || e[3] < w[1]);
        }

        test_int(tiles[i]->reshapes - before[i], hit ? 1 : 0);
        touched += hit;
        untouched += !hit;
        before[i] = tiles[i]->reshapes;
    }

    test_assert(touched > 0);
    test_assert(untouched > 0);

    int32_t qtouched = 0, quntouched = 0;
    qtiles = box_terrain_query_tiles(world, terrain, &n);
    test_int(n, qcount);
    for (i = 0; i < qcount; i ++) {
        const box_terrain_query_tile_t *q = qtiles[i];
        double s = q->window[2] / (double)(q->texels - 1);
        double w[4] = { q->window[0] - s, q->window[1] - s, q->window[0] + q->window[2] + s,
            q->window[1] + q->window[2] + s };
        bool hit = false;
        for (k = 0; k < 2; k ++) {
            const double *e = &expect[k * 4];
            hit |= !(e[0] > w[2] || e[2] < w[0] || e[1] > w[3] || e[3] < w[1]);
        }

        test_int(q->reshapes - qbefore[i], hit ? 1 : 0);
        qtouched += hit;
        quntouched += !hit;
    }

    test_assert(qtouched > 0);
    test_assert(quntouched > 0);

    ecs_progress(world, 0);
    test_assert(box_terrain_modifier_dirty(world, terrain, &dirty) == NULL);
    tiles = box_terrain_tiles(world, terrain, &n);
    for (i = 0; i < count; i ++) {
        test_int(tiles[i]->reshapes, before[i]);
    }

    ecs_delete(world, mound);
    ecs_progress(world, 0);
    r = box_terrain_modifier_dirty(world, terrain, &dirty);
    test_int(dirty, 1);
    for (i = 0; i < 4; i ++) {
        test_assert(fabs(r[i] - expect[4 + i]) < 1e-4);
    }

    tiles = box_terrain_tiles(world, terrain, &n);
    for (i = 0; i < n; i ++) {
        test_assert(tiles[i]->chains[0] == NULL);
        test_assert(tiles[i]->chains[1] == NULL);
    }

    ecs_fini(world);
    box_render_null_free(null);
}

void TerrainModifier_target_resolution(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 20, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_add_id(world, camera, WorldFocus);
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t height = ecs_new(world);
    ecs_set(world, height, TexConstant, {.value = {0, 0, 0, 0}});
    ecs_entity_t terrain = ecs_new(world);
    ecs_set(world, terrain, Position, {0, -3, 0});
    ecs_set(world, terrain, Terrain, {.height = height, .tile_size = 16, .resolution = 17,
        .levels = 2, .lod_distance = 48, .budget = 1000});
    ecs_entity_t pad = ecs_new_w_pair(world, EcsChildOf, terrain);
    ecs_set(world, pad, Position, {0, 5, 0});
    ecs_set(world, pad, Rectangle, {.size = {6, 6}});
    ecs_set(world, pad, TerrainModifier, {.target = TargetFixed, .height = 0.5f,
        .strength = 1});
    ecs_entity_t square = ecs_new_w_pair(world, EcsChildOf, terrain);
    ecs_set(world, square, Position, {20, 0, 0});
    ecs_set(world, square, Rectangle, {.size = {6, 6}});
    ecs_set(world, square, TerrainModifier, {.target = TargetGround, .strength = 1});
    ecs_entity_t ramp = ecs_new_w_pair(world, EcsChildOf, terrain);
    Path3D *path = ecs_ensure(world, ramp, Path3D);
    path->start[0] = -10;
    path->start[1] = 1;
    path->start[2] = 10;
    PathSegment3D *seg = ecs_vec_append_t(NULL, &path->segments, PathSegment3D);
    ecs_os_memset_t(seg, 0, PathSegment3D);
    seg->kind = PathLine;
    seg->end[0] = 10;
    seg->end[1] = 4;
    seg->end[2] = 10;
    ecs_modified(world, ramp, Path3D);
    ecs_set(world, ramp, TerrainModifier, {.width = 4, .target = TargetPath, .strength = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    const TerrainModifierStatus *s = ecs_get(world, pad, TerrainModifierStatus);
    test_assert(s != NULL);
    test_bool(s->resolved, true);
    test_flt(s->target, 5.0f);
    test_int(ecs_vec_count(&s->heights), 0);

    s = ecs_get(world, square, TerrainModifierStatus);
    test_assert(s != NULL);
    test_bool(s->resolved, false);

    s = ecs_get(world, ramp, TerrainModifierStatus);
    test_assert(s != NULL);
    test_bool(s->resolved, true);
    test_int(ecs_vec_count(&s->heights), 2);
    test_flt(ecs_vec_get_t(&s->heights, float, 0)[0], 1.0f);
    test_flt(ecs_vec_get_t(&s->heights, float, 1)[0], 4.0f);

    const box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, terrain);
    box_terrain_modifier_t **list = ecs_vec_first(&mods->list);
    test_int(ecs_vec_count(&mods->list), 3);
    for (int32_t i = 0; i < 3; i ++) {
        test_bool(list[i]->drawn, list[i]->entity != square);
        if (list[i]->entity == ramp) {
            const vec3 *profile = ecs_vec_first(&list[i]->profile);
            test_int(ecs_vec_count(&list[i]->profile), 2);
            test_flt(profile[0][0], -10.0f);
            test_flt(profile[0][2], 1.0f);
            test_flt(profile[1][0], 10.0f);
            test_flt(profile[1][2], 4.0f);
        } else if (list[i]->entity == square) {
            test_int(ecs_vec_count(&list[i]->probes), 1);
        }
    }

    ecs_set(world, pad, Position, {0, 6, 0});
    ecs_progress(world, 0);
    s = ecs_get(world, pad, TerrainModifierStatus);
    test_flt(s->target, 6.0f);

    ecs_fini(world);
    box_render_null_free(null);
}

void TerrainModifier_sculpt_save_load(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    char *dir = flecs_asprintf("/tmp/box_sculpt_%d", (int)getpid());
    char *first = flecs_asprintf("%s/0_0.png", dir), *second = flecs_asprintf("%s/1_0.png", dir);
    ecs_entity_t carve = ecs_entity(world, { .name = "carve" });
    ecs_set(world, carve, TerrainModifier, {.op = ModifierSculpt, .strength = 1});
    ecs_set(world, carve, TerrainSculpt, {.path = dir});
    test_assert(box_terrain_sculpt_get(world, carve) != NULL);
    test_int(ecs_map_count(&box_terrain_sculpt_get(world, carve)->tiles), 0);
    test_assert(ecs_script_run(world, "raise", "const r = box.terrain.sculpt_raise("
        "carve, 10, 10, 4, 2)\nconst s = box.terrain.sculpt_raise(carve, 31.5, 10, 4, -1)\n"
        "const t = box.terrain.sculpt_save(carve)\n"
        "const u = box.terrain.sculpt_raise(carve, 10, 10, 0, 2)", NULL) == 0);
    box_terrain_sculpt_t *sculpt = box_terrain_sculpt_get(world, carve);
    test_assert(sculpt != NULL);
    test_int(ecs_map_count(&sculpt->tiles), 2);
    test_assert(access(first, F_OK) == 0);
    test_assert(access(second, F_OK) == 0);
    ecs_fini(world);

    world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_set_backend(world, &backend);
    carve = ecs_entity(world, { .name = "carve" });
    ecs_set(world, carve, TerrainModifier, {.op = ModifierSculpt, .strength = 1});
    ecs_set(world, carve, TerrainSculpt, {.path = dir});
    sculpt = box_terrain_sculpt_get(world, carve);
    test_assert(sculpt != NULL);
    test_int(ecs_map_count(&sculpt->tiles), 2);
    const box_terrain_sculpt_tile_t *t = ecs_map_get_deref(&sculpt->tiles,
        box_terrain_sculpt_tile_t, 0);
    test_assert(t != NULL);
    float step = BOX_TERRAIN_SCULPT_RANGE / 32768.0f;
    test_assert(fabsf(t->deltas[20 * 64 + 20] - 2.0f) <= step);
    test_assert(fabsf(t->deltas[20 * 64 + 24] - 1.125f) <= step);
    test_assert(fabsf(t->deltas[20 * 64 + 63] - -1.0f) <= step);
    test_assert(fabsf(t->deltas[0]) <= step);
    t = ecs_map_get_deref(&sculpt->tiles, box_terrain_sculpt_tile_t, (uint64_t)1 << 32);
    test_assert(t != NULL);
    test_assert(fabsf(t->deltas[20 * 64] - -0.96899f) <= step + 1e-4f);
    ecs_fini(world);

    unlink(first);
    unlink(second);
    rmdir(dir);
    ecs_os_free(first);
    ecs_os_free(second);
    ecs_os_free(dir);
    box_render_null_free(null);
}

/** Once the modifiers settled, a frame in which nothing they read changed does not update them,
 * nor does the camera moving over the terrain. */
void TerrainModifier_idle_updates_nothing(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 20, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_add_id(world, camera, WorldFocus);
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t height = ecs_new(world);
    ecs_set(world, height, TexConstant, {.value = {0, 0, 0, 0}});
    ecs_entity_t terrain = ecs_new(world);
    ecs_set(world, terrain, Terrain, {.height = height, .tile_size = 16, .resolution = 17,
        .levels = 2, .lod_distance = 48, .budget = 1000});
    ecs_entity_t group = ecs_new_w_pair(world, EcsChildOf, terrain);
    ecs_set(world, group, Position, {0, 0, 0});
    ecs_entity_t pad = ecs_new_w_pair(world, EcsChildOf, group);
    ecs_set(world, pad, Position, {0, 5, 0});
    ecs_set(world, pad, Rectangle, {.size = {6, 6}});
    ecs_set(world, pad, TerrainModifier, {.target = TargetFixed, .height = 0.5f,
        .strength = 1});
    int32_t i;
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }

    const box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, terrain);
    int32_t updates = mods->updates, derived = box_terrain_derived(world);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }

    ecs_set(world, camera, Position, {5, 20, 3});
    ecs_progress(world, 0);
    ecs_set(world, camera, Position, {9, 20, 7});
    ecs_progress(world, 0);
    mods = box_terrain_modifiers_get(world, terrain);
    test_int(mods->updates, updates);
    test_int(box_terrain_derived(world), derived);
    test_int(ecs_vec_count(&mods->list), 1);

    ecs_fini(world);
    box_render_null_free(null);
}

/** Each input of the modifiers updates them again: the transform of an ancestor, the value and
 * the shape of a modifier, a modifier added under a new parent, the emitted modifiers, an anchor
 * moved and a sculpt stroke. */
void TerrainModifier_inputs_update_again(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 20, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_add_id(world, camera, WorldFocus);
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t height = ecs_new(world);
    ecs_set(world, height, TexConstant, {.value = {0, 0, 0, 0}});
    ecs_entity_t terrain = ecs_new(world);
    ecs_set(world, terrain, Terrain, {.height = height, .tile_size = 16, .resolution = 17,
        .levels = 2, .lod_distance = 48, .budget = 1000});
    ecs_entity_t group = ecs_new_w_pair(world, EcsChildOf, terrain);
    ecs_set(world, group, Position, {0, 0, 0});
    ecs_entity_t pad = ecs_new_w_pair(world, EcsChildOf, group);
    ecs_set(world, pad, Position, {0, 5, 0});
    ecs_set(world, pad, Rectangle, {.size = {6, 6}});
    ecs_set(world, pad, TerrainModifier, {.target = TargetFixed, .height = 0.5f,
        .strength = 1});
    int32_t i;
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }

    const TerrainModifierStatus *s = ecs_get(world, pad, TerrainModifierStatus);
    test_flt(s->target, 5.0f);
    ecs_set(world, group, Position, {0, 2, 0});
    ecs_progress(world, 0);
    s = ecs_get(world, pad, TerrainModifierStatus);
    test_flt(s->target, 7.0f);
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, 0);
    }

    ecs_set(world, pad, TerrainModifier, {.target = TargetFixed, .height = 0.5f,
        .strength = 1, .falloff = 3});
    ecs_progress(world, 0);
    const box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, terrain);
    box_terrain_modifier_t **list = ecs_vec_first(&mods->list);
    test_flt(list[0]->falloff, 3.0f);
    double core = list[0]->core[2];
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, 0);
    }

    ecs_set(world, pad, Rectangle, {.size = {10, 10}});
    ecs_progress(world, 0);
    mods = box_terrain_modifiers_get(world, terrain);
    list = ecs_vec_first(&mods->list);
    test_assert(fabs(list[0]->core[2] - (core + 2.0)) < 1e-4);
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, 0);
    }

    ecs_entity_t other = ecs_new(world);
    ecs_entity_t mound = ecs_new_w_pair(world, EcsChildOf, other);
    ecs_set(world, mound, Rectangle, {.size = {4, 4}});
    ecs_set(world, mound, TerrainModifier, {.op = ModifierAdd, .height = 1, .strength = 1});
    ecs_progress(world, 0);
    mods = box_terrain_modifiers_get(world, terrain);
    test_int(ecs_vec_count(&mods->list), 1);
    ecs_add_pair(world, other, EcsChildOf, group);
    ecs_progress(world, 0);
    mods = box_terrain_modifiers_get(world, terrain);
    test_int(ecs_vec_count(&mods->list), 2);
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, 0);
    }

    ecs_entity_t heap = ecs_new(world);
    ecs_set(world, heap, Rectangle, {.size = {4, 4}});
    ecs_set(world, heap, TerrainModifier, {.op = ModifierAdd, .height = 1, .strength = 1});
    ecs_add_pair(world, heap, EcsChildOf, terrain);
    ecs_progress(world, 0);
    mods = box_terrain_modifiers_get(world, terrain);
    test_int(ecs_vec_count(&mods->list), 3);
    ecs_entity_t emitted[] = { heap };
    box_terrain_modifiers_emit(world, terrain, emitted, 1);
    ecs_progress(world, 0);
    mods = box_terrain_modifiers_get(world, terrain);
    list = ecs_vec_first(&mods->list);
    test_assert(list[2]->entity == heap);
    test_bool(list[2]->emitted, true);
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, 0);
    }

    ecs_enable(world, mound, false);
    ecs_progress(world, 0);
    mods = box_terrain_modifiers_get(world, terrain);
    test_int(ecs_vec_count(&mods->list), 2);
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, 0);
    }

    int32_t updates = mods->updates;
    ecs_entity_t anchor = ecs_new_w_pair(world, EcsChildOf, terrain);
    ecs_set(world, anchor, Position, {30, 0, 30});
    ecs_set(world, anchor, TerrainAnchor, {.factor = 1});
    ecs_progress(world, 0);
    mods = box_terrain_modifiers_get(world, terrain);
    test_assert(mods->updates > updates);
    test_int(ecs_map_count(&mods->anchors), 1);
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, 0);
    }

    updates = box_terrain_modifiers_get(world, terrain)->updates;
    ecs_set(world, anchor, Position, {34, 0, 30});
    ecs_progress(world, 0);
    test_assert(box_terrain_modifiers_get(world, terrain)->updates > updates);
    ecs_delete(world, anchor);
    ecs_progress(world, 0);
    test_int(ecs_map_count(&box_terrain_modifiers_get(world, terrain)->anchors), 0);

    ecs_fini(world);
    box_render_null_free(null);
}

void TerrainModifier_river_point_width(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    ecs_singleton_get_mut(world, App)->headless = true;
    ecs_singleton_modified(world, App);

    char *path = box_app_locate("etc/scenes/pcg-medieval/river-example.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    test_int(ecs_script_run(world, "straight_channel",
        "using box.geometry\n"
        "ground { stream {\n"
        "  Path3D: {start: {-6,0,0}, segments: [{kind: Line,end: {0,0,0}},"
        "{kind: Line,end: {6,0,0}}]}\n"
        "  PathPoints: {points: [{6}, {2}, {0}]}\n"
        "} }\n", NULL), 0);

    ecs_entity_t ground = ecs_lookup(world, "ground");
    ecs_entity_t river = ecs_lookup_child(world, ground, "stream");
    float widths[] = {2, 5, 2};
    for (int pass = 0; pass < 3; pass ++) {
        PathPoints *points = ecs_get_mut(world, river, PathPoints);
        ecs_vec_get_t(&points->points, PathPoint, 1)->width = widths[pass];
        ecs_modified(world, river, PathPoints);
        ecs_progress(world, 0);
        ecs_progress(world, 0);

        const box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, ground);
        test_assert(mods != NULL);
        test_int(ecs_vec_count(&mods->list), 1);
        const box_terrain_modifier_t *bed = *ecs_vec_first_t(&mods->list, box_terrain_modifier_t*);
        test_int(ecs_vec_count(&bed->distance.scales), 3);
        const float *scales = ecs_vec_first(&bed->distance.scales);
        test_flt(bed->distance.width, 6 * 0.12f);
        test_flt(scales[0], 1);
        test_flt(scales[1], widths[pass] / 6);
        test_flt(scales[2], 2.6f / 6);

        float left = 0, right = 0;
        ecs_iter_t it = ecs_children(world, river);
        while (ecs_children_next(&it)) {
            for (int i = 0; i < it.count; i ++) {
                const Mesh3 *mesh = ecs_get(world, it.entities[i], Mesh3);
                if (!mesh) {
                    continue;
                }
                const vec3 *vertices = ecs_vec_first(&mesh->vertices);
                for (int j = 0; j < ecs_vec_count(&mesh->vertices); j ++) {
                    if (fabsf(vertices[j][0]) < 0.001f) {
                        left = fminf(left, vertices[j][2]);
                        right = fmaxf(right, vertices[j][2]);
                    }
                }
            }
        }

        test_flt(right - left, widths[pass]);
    }

    ecs_fini(world);
}

void TerrainModifier_bend_updates(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 20, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_add_id(world, camera, WorldFocus);
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t flat = ecs_new(world), grass = ecs_new(world), soil = ecs_new(world);
    ecs_set(world, flat, TexConstant, {0});
    ecs_set(world, grass, TerrainMaterial, {.size = 2});
    ecs_set(world, soil, TerrainMaterial, {.size = 2});
    ecs_entity_t base = ecs_new(world), bank = ecs_new(world);
    Biome *b = ecs_ensure(world, base, Biome);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){ .material = grass };
    ecs_modified(world, base, Biome);
    b = ecs_ensure(world, bank, Biome);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){ .material = soil };
    ecs_modified(world, bank, Biome);
    ecs_entity_t land = ecs_new(world);
    ecs_set(world, land, Terrain, {.height = flat, .biome = base, .tile_size = 16,
        .resolution = 65, .levels = 1, .lod_distance = 128, .budget = 1000});
    ecs_entity_t e = ecs_new_w_pair(world, EcsChildOf, land);
    Path3D *path = ecs_ensure(world, e, Path3D);
    path->start[0] = -128;
    for (int i = 1; i <= 64; i ++) {
        *ecs_vec_append_t(NULL, &path->segments, PathSegment3D) = (PathSegment3D){
            .kind = PathCentripetal, .end = {4 * i - 128, 0, i == 32 ? 2 : 0} };
    }
    ecs_modified(world, e, Path3D);
    ecs_set(world, e, TerrainArea, {.width = 3, .opacity = 1, .falloff = 0.3f, .biome = bank});
    ecs_set(world, e, TerrainModifier, {.width = 3, .target = TargetPath, .strength = 1,
        .op = ModifierFlatten, .height = -1, .falloff = 1});
    for (int i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }
    int count;
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, land, &count);
    const box_terrain_tile_t *far = NULL;
    for (int i = 0; i < count; i ++) {
        if (tiles[i]->shape.ix == -5 && tiles[i]->shape.iz == 0) {
            far = tiles[i];
        }
    }
    test_assert(far != NULL);
    int restacks = far->restacks, reshapes = far->reshapes;
    uint32_t control = far->shape.control;
    path = ecs_get_mut(world, e, Path3D);
    ecs_vec_get_t(&path->segments, PathSegment3D, 31)->end[2] = 4;
    ecs_modified(world, e, Path3D);
    ecs_progress(world, 0);
    for (int k = 0; k < 2; k ++) {
        const double *r = k ? box_terrain_area_dirty(world, land, &count) :
            box_terrain_modifier_dirty(world, land, &count);
        test_assert(count > 0);
        for (int i = 0; i < count; i ++) {
            test_assert(r[i * 4] >= -32 && r[i * 4 + 2] <= 32);
        }
    }
    ecs_progress(world, 0);
    test_int(far->restacks, restacks);
    test_int(far->reshapes, reshapes);
    test_uint(far->shape.control, control);
    ecs_set(world, e, Position, {0, 0, 5});
    ecs_progress(world, 0);
    test_assert(far->restacks > restacks);
    test_assert(far->reshapes > reshapes);
    ecs_fini(world);
}

void TerrainModifier_long_path_window(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);
    Path3D *path = ecs_ensure(world, e, Path3D);
    path->start[0] = -512;
    for (int i = 1; i < 256; i ++) {
        *ecs_vec_append_t(NULL, &path->segments, PathSegment3D) = (PathSegment3D){
            .kind = PathCentripetal, .end = {4 * i - 512, 0, i == 127 ? 4 : 0} };
    }
    ecs_modified(world, e, Path3D);
    double origin[3] = {0}, bounds[4];
    TexAreaDistance distance = {0};
    test_assert(box_terrain_shape_distance(world, e, origin, 4, SectionUniform,
        &distance, bounds));
    test_assert(bounds[3] >= 4);
    int n = ecs_vec_count(&distance.points);
    test_assert(n >= 256);
    for (int i = 0; i < n; i ++) {
        *ecs_vec_append_t(NULL, &distance.scales, float) = 1.0f - i * 0.001f;
    }
    distance.range = 1;
    uint32_t words[4 * 32] = {0};
    double area[] = { -258, -1, -254, 1 };
    int32_t count = 0;
    test_assert(box_texture_area_pack(&distance, origin, area, 32, words, &count) == NULL);
    test_int(count, 7);
    float first, last;
    ecs_os_memcpy_t(&first, &words[8], float);
    ecs_os_memcpy_t(&last, &words[24], float);
    test_assert(first == -264 && last == -248);
    ecs_vec_fini_t(NULL, &distance.scales, float);
    ecs_vec_fini_t(NULL, &distance.points, vec2);
    ecs_fini(world);
}

void TerrainModifier_river_strip(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t material = ecs_new(world), river = ecs_new(world);
    Path3D *path = ecs_ensure(world, river, Path3D);
    for (int i = 1; i <= 3; i ++) {
        *ecs_vec_append_t(NULL, &path->segments, PathSegment3D) = (PathSegment3D){
            .kind = PathLine, .end = {i * 8, i == 1 ? 0 : 1, 0} };
    }
    ecs_modified(world, river, Path3D);
    ecs_set(world, river, TerrainWater, {
        .material = material, .width = 4, .target = TargetPath });
    ecs_progress(world, 0);

    int flat = 0, slope = 0;
    double area = 0;
    ecs_iter_t it = ecs_children(world, river);
    while (ecs_children_next(&it)) {
        for (int i = 0; i < it.count; i ++) {
            const Mesh3 *mesh = ecs_get(world, it.entities[i], Mesh3);
            if (!mesh) {
                continue;
            }
            const vec3 *v = ecs_vec_first(&mesh->vertices);
            const uint32_t *idx = ecs_vec_first(&mesh->indices);
            for (int j = 0; j < ecs_vec_count(&mesh->indices); j += 3) {
                const float *a = v[idx[j]], *b = v[idx[j + 1]], *c = v[idx[j + 2]];
                float x = (a[0] + b[0] + c[0]) / 3;
                if (x <= 0 || x >= 24) {
                    continue;
                }
                double twice = (b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2]);
                test_assert(twice >= 0);
                area += twice * 0.5;
                if (x < 8) {
                    flat ++;
                } else if (x < 16) {
                    slope ++;
                }
            }
        }
    }
    test_assert(fabs(area - 96) < 0.001);
    test_assert(flat > 0 && flat < slope);
    ecs_fini(world);
}

void TerrainModifier_river_straight_spans(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t material = ecs_new(world), river = ecs_new(world);
    Path3D *path = ecs_ensure(world, river, Path3D);
    for (int i = 1; i <= 32; i ++) {
        *ecs_vec_append_t(NULL, &path->segments, PathSegment3D) = (PathSegment3D){
            .kind = PathCentripetal, .end = {i * 4, 0, 0} };
    }
    ecs_modified(world, river, Path3D);
    ecs_set(world, river, TerrainWater, { .material = material, .width = 4 });
    ecs_progress(world, 0);
    int faces = 0;
    double area = 0;
    ecs_iter_t it = ecs_children(world, river);
    while (ecs_children_next(&it)) {
        for (int i = 0; i < it.count; i ++) {
            const Mesh3 *m = ecs_get(world, it.entities[i], Mesh3);
            if (!m) {
                continue;
            }
            const vec3 *v = ecs_vec_first(&m->vertices);
            const uint32_t *idx = ecs_vec_first(&m->indices);
            for (int j = 0; j < ecs_vec_count(&m->indices); j += 3) {
                const float *a = v[idx[j]], *b = v[idx[j + 1]], *c = v[idx[j + 2]];
                float x = (a[0] + b[0] + c[0]) / 3;
                if (x > 4 && x < 124) {
                    area += ((b[2] - a[2]) * (c[0] - a[0]) -
                        (b[0] - a[0]) * (c[2] - a[2])) * 0.5;
                    faces ++;
                }
            }
        }
    }
    test_assert(fabs(area - 480) < 0.001);
    test_assert(faces <= 120);
    ecs_fini(world);
}

void TerrainModifier_level_path_target(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {0, 10, 0});
    ecs_add_id(world, focus, WorldFocus);
    ecs_entity_t flat = ecs_new(world);
    ecs_set(world, flat, TexConstant, {0});
    ecs_entity_t land = ecs_new(world);
    ecs_set(world, land, Terrain, {.height = flat, .tile_size = 16, .resolution = 33,
        .levels = 1, .lod_distance = 32, .budget = 64});
    ecs_entity_t road = ecs_new_w_pair(world, EcsChildOf, land);
    Path3D *path = ecs_ensure(world, road, Path3D);
    path->start[0] = -8;
    path->start[1] = 1;
    *ecs_vec_append_t(NULL, &path->segments, PathSegment3D) = (PathSegment3D){
        .kind = PathLine, .end = {8, 1, 0} };
    ecs_modified(world, road, Path3D);
    ecs_set(world, road, TerrainModifier, {.op = ModifierFlatten, .target = TargetPath,
        .width = 4, .strength = 1, .height = 0.25f});
    for (int k = 0; k < 3; k ++) {
        path = ecs_get_mut(world, road, Path3D);
        ecs_vec_get_t(&path->segments, PathSegment3D, 0)->end[1] = k == 1 ? 2 : 1;
        ecs_modified(world, road, Path3D);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        ecs_iter_t it = ecs_each(world, TerrainModifiersNode);
        int found = 0;
        while (ecs_each_next(&it)) {
            const TerrainModifiersNode *nodes = ecs_field(&it, TerrainModifiersNode, 0);
            for (int i = 0; i < it.count; i ++) {
                const box_terrain_step_word_t *step = ecs_vec_first(&nodes[i].steps);
                test_assert(step != NULL);
                if (k != 1) {
                    test_uint(step->v[3], 0);
                    float value;
                    ecs_os_memcpy(&value, &step[1].v[1], ECS_SIZEOF(float));
                    test_flt(value, 1.25f);
                } else {
                    found += step->v[3] != 0;
                }
                found += k != 1;
            }
        }
        test_assert(found > 0);
    }
    ecs_fini(world);
}

void TerrainModifier_path_query_spacing(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {0, 4, 0});
    ecs_add_id(world, focus, WorldFocus);
    ecs_entity_t flat = ecs_new(world);
    ecs_set(world, flat, TexConstant, {0});
    ecs_entity_t land = ecs_new(world);
    ecs_set(world, land, Terrain, {.height = flat, .tile_size = 8, .resolution = 65,
        .levels = 1, .query_spacing = 2, .lod_distance = 32, .budget = 256});
    ecs_entity_t road = ecs_new_w_pair(world, EcsChildOf, land);
    Path3D *path = ecs_ensure(world, road, Path3D);
    path->start[0] = -8;
    *ecs_vec_append_t(NULL, &path->segments, PathSegment3D) = (PathSegment3D){
        .kind = PathLine, .end = {8, 0, 0} };
    ecs_modified(world, road, Path3D);
    ecs_set(world, road, TerrainModifier, {.op = ModifierFlatten, .target = TargetPath,
        .width = 2, .falloff = 0.5f, .strength = 1, .height = -1});
    for (int i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }
    int32_t count = 0;
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, land, &count);
    const box_terrain_tile_t *near = NULL, *far = NULL;
    for (int i = 0; i < count; i ++) {
        if (!tiles[i]->shape.ix) {
            if (!tiles[i]->shape.iz) near = tiles[i];
            if (tiles[i]->shape.iz == 2) far = tiles[i];
        }
    }
    test_assert(near && far);
    int near_before = near->reshapes, far_before = far->reshapes;
    path = ecs_get_mut(world, road, Path3D);
    ecs_vec_get_t(&path->segments, PathSegment3D, 0)->end[2] = 1;
    ecs_modified(world, road, Path3D);
    ecs_progress(world, 0);
    test_assert(near->reshapes > near_before);
    test_int(far->reshapes, far_before);
    const box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, land);
    double window[4] = {0, 16, 8, 24};
    test_bool(box_terrain_modifiers_touch(mods, window), true);
    ecs_fini(world);
}

void TerrainModifier_direct_height_steps(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {0, 4, 0});
    ecs_add_id(world, focus, WorldFocus);
    ecs_entity_t flat = ecs_new(world);
    ecs_set(world, flat, TexConstant, {0});
    ecs_entity_t land = ecs_new(world);
    ecs_set(world, land, Terrain, {.height = flat, .tile_size = 16, .resolution = 33,
        .levels = 1, .lod_distance = 32, .budget = 64});
    ecs_entity_t patch = ecs_new_w_pair(world, EcsChildOf, land);
    ecs_set(world, patch, Rectangle, {.size = {6, 4}});
    ecs_entity_t outputs[2] = {0};
    for (int k = 0; k < 4; k ++) {
        bool smooth = k == 2;
        ecs_set(world, patch, TerrainModifier, {.op = smooth ? ModifierSmooth : ModifierAdd,
            .smooth = 1, .strength = 1, .height = k + 1});
        for (int i = 0; i < 3; i ++) {
            ecs_progress(world, 0);
        }
        int32_t count = 0;
        box_terrain_tile_t *const *tiles = box_terrain_tiles(world, land, &count);
        int32_t i = 0;
        while (i < count && (tiles[i]->shape.ix || tiles[i]->shape.iz)) i ++;
        test_assert(i < count);
        for (int j = 0; j < 2; j ++) {
            const box_terrain_chain_t *c = tiles[i]->chains[j];
            test_assert(c != NULL);
            if (k) {
                test_uint(outputs[j], c->output);
            }
            outputs[j] = c->output;
            test_bool(ecs_has(world, c->texture, TextureGraph), smooth);
            test_bool(ecs_has(world, c->output, TerrainModifiersNode), !smooth);
            test_bool(ecs_has(world, c->output, TerrainHeightsNode), smooth);
            ecs_entity_t e = j ? tiles[i]->shape.rough : tiles[i]->shape.texture;
            test_uint(ecs_get(world, e, TextureGraph)->output, c->output);
        }
    }
    ecs_fini(world);
}

void TerrainModifier_uniform_section_window(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    TexAreaDistance path = {.kind = ShapePolyline, .width = 2, .range = 1};
    const vec2 points[] = {{-1, 0}, {10, 0}, {10, 10}, {20, 20}, {20, 1}, {1, 1}};
    for (int32_t i = 0; i < 6; i ++) {
        float *p = *ecs_vec_append_t(NULL, &path.points, vec2);
        ecs_os_memcpy(p, points[i], ECS_SIZEOF(vec2));
        *ecs_vec_append_t(NULL, &path.scales, float) = 1;
    }
    uint32_t packed[32] = {0};
    double origin[2] = {0, 0}, window[4] = {-1, -1, 1, 1};
    int32_t count = 0;
    test_assert(!box_texture_area_pack(&path, origin, window, 8, packed, &count));
    test_int(count, 4);
    test_int(packed[3], 0);
    float ends[8];
    ecs_os_memcpy(ends, packed + 8, ECS_SIZEOF(ends));
    test_flt(ends[0], -1);
    test_flt(ends[2], 10);
    test_flt(ends[4], 20);
    test_flt(ends[6], 1);
    *ecs_vec_get_t(&path.scales, float, 0) = 0.5f;
    test_assert(!box_texture_area_pack(&path, origin, NULL, 8, packed, &count));
    test_int(count, 8);
    test_int(packed[3], 1);
    ecs_vec_fini_t(NULL, &path.scales, float);
    ecs_vec_fini_t(NULL, &path.points, vec2);
    ecs_fini(world);
}

void TerrainModifier_disjoint_section_windows(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    TexAreaDistance path = {.kind = ShapePolyline, .width = 2, .range = 1};
    const vec2 points[] = {{-1, 0}, {-10, 0}, {-10, 10}, {10, 10}, {10, 1}, {1, 1}};
    for (int32_t i = 0; i < 6; i ++) {
        float *p = *ecs_vec_append_t(NULL, &path.points, vec2);
        ecs_os_memcpy(p, points[i], ECS_SIZEOF(vec2));
        *ecs_vec_append_t(NULL, &path.scales, float) = (float)(i + 1) / 8;
    }
    uint32_t packed[24] = {0};
    double window[4] = {-1, -1, 1, 1};
    int32_t count = 0;
    test_assert(!box_texture_area_pack(&path, NULL, window, 6, packed, &count));
    test_int(count, 6);
    test_int(packed[3], 1);
    float ends[16];
    ecs_os_memcpy(ends, packed + 8, ECS_SIZEOF(ends));
    test_flt(ends[0], -1);
    test_flt(ends[4], -10);
    test_flt(ends[6], 0.25);
    test_flt(ends[7], 0);
    test_flt(ends[8], 10);
    test_flt(ends[10], 0.625);
    test_flt(ends[11], 1);
    test_flt(ends[12], 1);
    test_flt(ends[15], 0);
    ecs_vec_fini_t(NULL, &path.scales, float);
    ecs_vec_fini_t(NULL, &path.points, vec2);
    ecs_fini(world);
}

void TerrainModifier_path_parameter_windows(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {0, 5, 0});
    ecs_add_id(world, focus, WorldFocus);
    ecs_entity_t flat = ecs_new(world);
    ecs_set(world, flat, TexConstant, {0});
    ecs_entity_t terrain = ecs_new(world);
    ecs_set(world, terrain, Terrain, {.height = flat, .tile_size = 16, .resolution = 65,
        .levels = 1, .query_spacing = 2, .lod_distance = 32, .budget = 64});
    ecs_entity_t e = ecs_new_w_pair(world, EcsChildOf, terrain);
    Path3D *path = ecs_ensure(world, e, Path3D);
    path->start[0] = -80;
    *ecs_vec_append_t(NULL, &path->segments, PathSegment3D) =
        (PathSegment3D){.kind = PathLine, .end = {0, 0, 0}};
    *ecs_vec_append_t(NULL, &path->segments, PathSegment3D) =
        (PathSegment3D){.kind = PathLine, .end = {0, 0, 80}};
    ecs_modified(world, e, Path3D);
    ecs_set(world, e, TerrainModifier, {.op = ModifierAdd, .height = 3, .strength = 1,
        .width = 2, .falloff = 2});
    for (int32_t i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }
    const box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, terrain);
    double corner[4] = {-75, 65, -65, 75};
    double side[4] = {-75, 10, -65, 12};
    double end[4] = {-75, -1, -65, 1};
    ecs_get_mut(world, e, TerrainModifier)->height = 4;
    ecs_modified(world, e, TerrainModifier);
    ecs_progress(world, 0);
    test_bool(box_terrain_modifiers_touch_at(mods, end, 1), true);
    test_bool(box_terrain_modifiers_touch_at(mods, corner, 1), false);
    test_bool(box_terrain_modifiers_touch_at(mods, side, 1), false);
    test_bool(box_terrain_modifiers_touch_at(mods, side, 16), true);
    ecs_get_mut(world, e, TerrainModifier)->width = 24;
    ecs_modified(world, e, TerrainModifier);
    ecs_progress(world, 0);
    test_bool(box_terrain_modifiers_touch_at(mods, side, 1), true);
    ecs_get_mut(world, e, TerrainModifier)->width = 2;
    ecs_modified(world, e, TerrainModifier);
    ecs_progress(world, 0);
    test_bool(box_terrain_modifiers_touch_at(mods, side, 1), true);
    test_bool(box_terrain_modifiers_touch_at(mods, corner, 1), false);
    ecs_fini(world);
}

void TerrainModifier_diagonal_section_windows(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    TexAreaDistance path = {.kind = ShapePolyline, .width = 2, .range = 2};
    const vec2 points[] = {{-10, -10}, {10, 10}, {10, -10}, {10, -10}};
    ecs_vec_set_count_t(NULL, &path.points, vec2, 4);
    ecs_os_memcpy(ecs_vec_first(&path.points), points, ECS_SIZEOF(points));
    const double windows[][4] = {{-10, 5, -5, 10}, {-5, -5, -4, -4}, {7, -10, 7, -9},
        {3, -1, 4, 0}, {13, 10, 14, 11}, {14, 10, 15, 11}};
    const int32_t counts[] = {2, 3, 4, 3, 4, 2};
    for (int i = 0; i < 6; i ++) {
        uint32_t out[20] = {0};
        int count = 0;
        test_assert(!box_texture_area_pack(&path, NULL, windows[i], 5, out, &count));
        test_int(count, counts[i]);
    }
    ecs_vec_fini_t(NULL, &path.points, vec2);
    ecs_fini(world);
}

void TerrainModifier_local_chain_support(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {0, 5, 0});
    ecs_add_id(world, focus, WorldFocus);
    ecs_entity_t flat = ecs_new(world);
    ecs_set(world, flat, TexConstant, {0});
    ecs_entity_t terrain = ecs_new(world);
    ecs_set(world, terrain, Terrain, {.height = flat, .tile_size = 16, .resolution = 65,
        .levels = 1, .query_spacing = 2, .lod_distance = 32, .budget = 64});
    ecs_entity_t e = ecs_new_w_pair(world, EcsChildOf, terrain);
    Path3D *path = ecs_ensure(world, e, Path3D);
    path->start[0] = -60;
    path->start[2] = -60;
    *ecs_vec_append_t(NULL, &path->segments, PathSegment3D) =
        (PathSegment3D){.kind = PathLine, .end = {60, 0, 60}};
    ecs_modified(world, e, Path3D);
    ecs_set(world, e, TerrainModifier, {.op = ModifierFlatten, .height = 2, .strength = 1,
        .width = 2, .falloff = 2, .edge_noise = {.amplitude = 1, .scale = 8}});
    for (int32_t i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }
    box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, terrain);
    test_assert(mods != NULL);
    box_terrain_chain_t *chain = NULL;
    box_terrain_chain_desc_t desc = {.single_use = true, .spacing = 1, .below = -1,
        .step = {1, 1}, .origin = {0, 8}, .rect = {0, 8, 2, 10}, .height = 3, .width = 3};
    box_terrain_chain_update(world, mods, &chain, &desc);
    test_assert(chain == NULL);
    desc.spacing = 4;
    box_terrain_chain_update(world, mods, &chain, &desc);
    test_assert(chain != NULL);
    desc.spacing = 1;
    desc.origin[1] = desc.rect[1] = 7;
    desc.rect[3] = 9;
    box_terrain_chain_update(world, mods, &chain, &desc);
    test_assert(chain != NULL);
    desc.origin[1] = desc.rect[1] = 24;
    desc.rect[3] = 26;
    box_terrain_chain_update(world, mods, &chain, &desc);
    test_assert(chain == NULL);
    ecs_fini(world);
}

void TerrainModifier_smooth_footprint(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {0, 5, 0});
    ecs_add_id(world, focus, WorldFocus);
    ecs_entity_t height = ecs_new(world);
    ecs_set(world, height, TexConstant, {0});
    ecs_entity_t terrain = ecs_new(world);
    ecs_set(world, terrain, Terrain, {.height = height, .tile_size = 16, .resolution = 17,
        .levels = 1, .query_spacing = 1, .lod_distance = 32, .budget = 1000});
    ecs_entity_t mound = ecs_new_w_pair(world, EcsChildOf, terrain);
    ecs_set(world, mound, Position, {500, 0, 500});
    ecs_set(world, mound, Rectangle, {.size = {2, 2}});
    ecs_set(world, mound, TerrainModifier, {.op = ModifierAdd, .height = 3, .strength = 1});
    ecs_entity_t blur = ecs_new_w_pair(world, EcsChildOf, terrain);
    ecs_set(world, blur, Rectangle, {.size = {800, 800}});
    ecs_set(world, blur, TerrainModifier, {.op = ModifierSmooth, .priority = 1, .smooth = 12,
        .strength = 1});
    for (int i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }
    int32_t count = 0;
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    test_assert(count > 0);
    const box_terrain_tile_t *t = tiles[0];
    const TerrainTiles *tt = ecs_get(world, terrain, TerrainTiles);
    double w[4];
    box_terrain_tile_reach(&tt->tiles->settings, t->shape.level, t->shape.ix, t->shape.iz, w);
    test_assert(t->chains[0] != NULL);
    test_int(t->chains[0]->count, 1);
    ecs_set(world, mound, Position, {w[2] + 8, 0, w[1] + 5});
    ecs_progress(world, 0);
    test_int(t->chains[0]->count, 2);
    test_uint(t->chains[0]->modifiers[0], mound);
    ecs_set(world, mound, Position, {w[2] + 11, 0, w[1] + 5});
    ecs_progress(world, 0);
    test_int(t->chains[0]->count, 2);
    uint64_t key = t->chains[0]->key;
    ecs_get_mut(world, mound, TerrainModifier)->height = 5;
    ecs_modified(world, mound, TerrainModifier);
    ecs_progress(world, 0);
    test_assert(t->chains[0]->key != key);
    box_terrain_query_tile_t *const *queries = box_terrain_query_tiles(world, terrain, &count);
    test_assert(count > 0);
    const box_terrain_query_tile_t *q = queries[0];
    ecs_set(world, mound, Position, {q->window[0] - 8, 0, q->window[1] + 5});
    ecs_progress(world, 0);
    test_assert(q->chain != NULL);
    test_int(q->chain->count, 2);
    ecs_set(world, mound, Position, {q->window[0] - 12, 0, q->window[1] + 5});
    ecs_progress(world, 0);
    test_int(q->chain->count, 2);
    ecs_delete(world, mound);
    ecs_progress(world, 0);
    test_int(q->chain->count, 1);
    ecs_fini(world);
}

void TerrainModifier_reuse_chain_nodes(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {0, 5, 0});
    ecs_add_id(world, focus, WorldFocus);
    ecs_entity_t flat = ecs_new(world);
    ecs_set(world, flat, TexConstant, {0});
    ecs_entity_t terrain = ecs_new(world);
    ecs_set(world, terrain, Terrain, {.height = flat, .tile_size = 16, .resolution = 17,
        .levels = 1, .query_spacing = 1, .lod_distance = 32, .budget = 1000});
    ecs_entity_t raise = ecs_new_w_pair(world, EcsChildOf, terrain);
    ecs_set(world, raise, Rectangle, {.size = {8, 8}});
    ecs_set(world, raise, TerrainModifier, {.op = ModifierAdd, .height = 1, .strength = 1});
    ecs_entity_t blur = ecs_new_w_pair(world, EcsChildOf, terrain);
    ecs_set(world, blur, Rectangle, {.size = {12, 12}});
    ecs_set(world, blur, TerrainModifier, {.op = ModifierSmooth, .priority = 1, .smooth = 3,
        .strength = 1});
    for (int i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
    }
    box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, terrain);
    box_terrain_chain_t *chain = NULL;
    box_terrain_chain_desc_t desc = {.single_use = true, .spacing = 1, .below = -1,
        .step = {1, 1}, .origin = {0, 0}, .rect = {0, 0, 4, 4}, .height = 5, .width = 5};
    box_terrain_chain_update(world, mods, &chain, &desc);
    test_assert(chain && !chain->direct);
    ecs_entity_t top = ecs_get(world, chain->texture, TextureGraph)->output;
    const TerrainModifiersNode *node = ecs_get(world, top, TerrainModifiersNode);
    ecs_entity_t source = node->source, bottom = node->height;
    test_uint(ecs_get(world, source, TexBlur)->input, bottom);
    uint64_t key = chain->key;
    ecs_get_mut(world, raise, TerrainModifier)->height = 2;
    ecs_modified(world, raise, TerrainModifier);
    ecs_progress(world, 0);
    box_terrain_chain_update(world, mods, &chain, &desc);
    test_assert(chain->key != key);
    test_uint(ecs_get(world, chain->texture, TextureGraph)->output, top);
    node = ecs_get(world, top, TerrainModifiersNode);
    test_uint(node->height, bottom);
    test_uint(node->source, source);
    test_uint(ecs_get(world, source, TexBlur)->input, bottom);
    ecs_delete(world, blur);
    ecs_progress(world, 0);
    box_terrain_chain_update(world, mods, &chain, &desc);
    test_assert(chain->direct);
    test_assert(!ecs_is_alive(world, top));
    test_assert(!ecs_is_alive(world, bottom));
    test_assert(!ecs_is_alive(world, source));
    test_assert(ecs_has(world, chain->output, TerrainModifiersNode));
    box_terrain_chain_release(world, mods, chain);
    ecs_fini(world);
}
