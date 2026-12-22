/**
 * @file TerrainPaint.c
 * @brief Tests for the editor commands that paint the materials of a Terrain: the paint area of a
 * material, strokes that paint and erase, saving the masks and the overlays.
 */

#include <box.h>
#include <bake_test.h>
#include <string.h>
#include "../../../../src/posix.h"
#include <math.h>
#include <sys/stat.h>
#include "render.h"
#include <box_render_null.h>

/** The scene of the tests: a terrain of grass with a court of dirt and a material it has not */
static const char *paint_scene =
    "using box.transform\n"
    "using box.texture\n"
    "using box.terrain\n"
    "\n"
    "grass { TerrainMaterial: {} }\n"
    "dirt { TerrainMaterial: {} }\n"
    "mud { TerrainMaterial: {} }\n"
    "meadow { Biome: {layers: [{material: grass}]} }\n"
    "yard { Biome: {layers: [{material: dirt}]} }\n"
    "\n"
    "land {\n"
    "  zero { nodes.Constant: {value: {0, 0, 0, 0}} }\n"
    "  flat { nodes.Split: {input: zero, channel: ChannelR} }\n"
    "  Terrain: {height: flat, biome: meadow, tile_size: 16, resolution: 17, levels: 2,\n"
    "    lod_distance: 48, budget: 1000, query_spacing: 0.5, query_radius: 20}\n"
    "\n"
    "  court {\n"
    "    Position: {20, 0, 0}\n"
    "    Rectangle: {size: {4, 4}}\n"
    "    TerrainArea: {biome: yard}\n"
    "  }\n"
    "}\n";

void TerrainPaint_paint_material(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    char *dir = flecs_asprintf("/tmp/box_editor_paint_%d", (int)getpid());
    int32_t i;
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    char *scene = flecs_asprintf("%s/scene.flecs", dir);
    test_int(mkdir(dir, 0755), 0);
    FILE *f = fopen(scene, "w");
    test_assert(f != NULL);
    fputs(paint_scene, f);
    fclose(f);
    bool error = true;
    char *out = box_command_run(world, s, "edit", &error);
    test_bool(error, false);
    ecs_os_free(out);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    char *cmd = flecs_asprintf("edit.open_scene %s", scene);
    out = box_command_run(world, s, cmd, &error);
    test_bool(error, false);
    ecs_os_free(out);
    ecs_os_free(cmd);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }

    unlink(scene);
    ecs_os_free(scene);

    const char *first[][3] = {
        { "eval \"box.editor.state.scene != 0\"", "true", NULL },
        { "eval \"box.editor.state.undo.count()\"", "0", NULL },
        { "edit.paint_material land dirt 0 0 3 1", "true", NULL },
        { "eval \"box.editor.state.undo.count()\"", "1", NULL },
        { "eval \"box.editor.script_code(box.editor.state.scene).contains(\\\"paint_dirt\\\")\"",
          "true", NULL }
    };
    for (i = 0; i < (int32_t)(sizeof(first) / sizeof(first[0])); i ++) {
        out = box_command_run(world, s, first[i][0], &error);
        test_bool(error, first[i][2] != NULL);
        test_assert(strstr(out, first[i][1]) != NULL);
        test_assert(error || !strcmp(out, first[i][1]));
        ecs_os_free(out);
    }

    ecs_entity_t area = ecs_lookup(world, "land.paint_dirt");
    test_assert(area != 0);
    const TerrainPaint *paint = ecs_get(world, area, TerrainPaint);
    test_assert(paint != NULL);
    char *folder = flecs_asprintf("%s/scene_paint/land/dirt", dir);
    test_str(paint->path, folder);
    const TerrainArea *a = ecs_get(world, area, TerrainArea);
    test_assert(a != NULL);
    test_int(a->priority, 100);
    test_int(a->channel, 0);
    test_assert(a->biome == ecs_lookup(world, "land.paint_dirt.ground"));
    const Biome *b = ecs_get(world, a->biome, Biome);
    test_assert(b != NULL);
    test_int(ecs_vec_count(&b->layers), 1);
    test_assert(ecs_vec_first_t(&b->layers, BiomeLayer)->material ==
        ecs_lookup(world, "dirt"));
    test_flt(box_terrain_paint_mask(world, area, 0, 0, 0), 1);

    const char *second[][3] = {
        { "edit.paint_material land dirt 4 0 1 0.5", "true", NULL },
        { "eval \"box.editor.state.undo.count()\"", "1", NULL },
        { "edit.paint_material land mud 0 0 3 0.25", "true", NULL },
        { "eval \"box.editor.state.undo.count()\"", "2", NULL }
    };
    for (i = 0; i < (int32_t)(sizeof(second) / sizeof(second[0])); i ++) {
        out = box_command_run(world, s, second[i][0], &error);
        test_bool(error, second[i][2] != NULL);
        test_assert(strstr(out, second[i][1]) != NULL);
        test_assert(error || !strcmp(out, second[i][1]));
        ecs_os_free(out);
    }

    ecs_entity_t mud = ecs_lookup(world, "land.paint_mud");
    test_assert(mud != 0);
    test_assert(fabsf(box_terrain_paint_mask(world, mud, 0, 0, 0) - 64.0f / 255.0f) < 1e-5f);
    test_assert(fabsf(box_terrain_paint_mask(world, area, 0, 0, 0) - 191.0f / 255.0f) < 1e-5f);
    test_assert(fabsf(box_terrain_paint_mask(world, area, 0, 4, 0) - 128.0f / 255.0f) < 1e-5f);

    const char *erase[][3] = {
        { "edit.paint_erase land 0 0 3 1", "true", NULL },
        { "edit.paint_erase land -20 0 3 1", "false", NULL },
        { "edit.paint_material land land.court 0 0 3 1", "has no TerrainMaterial", "" },
        { "edit.paint_material land.court dirt 0 0 3 1", "has no Terrain", "" },
        { "edit.paint_material land dirt 0 0 0 1", "A brush has a radius", "" },
        { "eval \"box.editor.state.undo.count()\"", "2", NULL },
        { "edit.paint_save land", "true", NULL }
    };
    for (i = 0; i < (int32_t)(sizeof(erase) / sizeof(erase[0])); i ++) {
        out = box_command_run(world, s, erase[i][0], &error);
        test_bool(error, erase[i][2] != NULL);
        test_assert(strstr(out, erase[i][1]) != NULL);
        test_assert(error || !strcmp(out, erase[i][1]));
        ecs_os_free(out);
    }

    test_flt(box_terrain_paint_mask(world, mud, 0, 0, 0), 0);
    test_flt(box_terrain_paint_mask(world, area, 0, 0, 0), 0);
    test_assert(box_terrain_paint_mask(world, area, 0, 4, 0) > 0.4f);
    test_assert(ecs_lookup(world, "land.paint_court") == 0);

    char *file = flecs_asprintf("%s/0_0.png", folder);
    test_assert(access(file, F_OK) == 0);
    unlink(file);
    ecs_os_free(file);
    file = flecs_asprintf("%s/0_-1.png", folder);
    test_assert(access(file, F_OK) == 0);
    unlink(file);
    ecs_os_free(file);
    test_int(rmdir(folder), 0);
    file = flecs_asprintf("%s/scene_paint/land/mud", dir);
    test_int(rmdir(file), 0);
    ecs_os_free(file);
    file = flecs_asprintf("%s/scene_paint/land", dir);
    test_int(rmdir(file), 0);
    ecs_os_free(file);
    file = flecs_asprintf("%s/scene_paint", dir);
    test_int(rmdir(file), 0);
    ecs_os_free(file);

    ecs_fini(world);
    box_render_null_free(null);
    test_int(rmdir(dir), 0);
    ecs_os_free(folder);
    ecs_os_free(dir);
}

void TerrainPaint_brush_and_overlay(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    char *dir = flecs_asprintf("/tmp/box_editor_brush_%d", (int)getpid());
    int32_t i;
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    char *scene = flecs_asprintf("%s/scene.flecs", dir);
    test_int(mkdir(dir, 0755), 0);
    FILE *f = fopen(scene, "w");
    test_assert(f != NULL);
    fputs(paint_scene, f);
    fclose(f);
    bool error = true;
    char *out = box_command_run(world, s, "edit", &error);
    test_bool(error, false);
    ecs_os_free(out);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    char *cmd = flecs_asprintf("edit.open_scene %s", scene);
    out = box_command_run(world, s, cmd, &error);
    test_bool(error, false);
    ecs_os_free(out);
    ecs_os_free(cmd);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }

    unlink(scene);
    ecs_os_free(scene);

    const char *steps[][3] = {
        { "eval \"box.editor.state.scene != 0\"", "true", NULL },
        { "eval \"box.editor.state.tool\"", "move", NULL },
        { "edit.paint_brush land dirt", "true", NULL },
        { "eval \"box.editor.state.tool\"", "paint", NULL },
        { "eval \"box.editor.state.paint_mode\"", "material", NULL },
        { "eval \"box.editor.brushing() == land\"", "true", NULL },
        { "eval \"box.editor.painting() == 0\"", "true", NULL },
        { "edit.paint_eraser land", "true", NULL },
        { "eval \"box.editor.state.paint_mode\"", "erase", NULL },
        { "edit.paint_leave", "true", NULL },
        { "eval \"box.editor.state.tool\"", "move", NULL },
        { "eval \"box.editor.brushing() == 0\"", "true", NULL },
        { "edit.paint_brush land land.court", "has no TerrainMaterial", "" },
        { "edit.paint_brush land.court dirt", "has no Terrain", "" },
        { "edit.paint_radius 100", "64", NULL },
        { "edit.paint_strength 0", "0.01", NULL },
        { "edit.terrain_overlay weight dirt", "weight", NULL },
        { "eval \"box.editor.state.overlay_material\"", "dirt", NULL },
        { "eval \"box.editor.overlay_terrain() == 0\"", "true", NULL },
        { "edit.select land", "land", NULL },
        { "eval \"box.editor.overlay_terrain() == land\"", "true", NULL },
        { "edit.terrain_overlay budget \"\"", "budget", NULL },
        { "edit.terrain_overlay none \"\"", "none", NULL },
        { "eval \"box.editor.overlay_terrain() == 0\"", "true", NULL },
        { "edit.terrain_overlay weight court", "No TerrainMaterial court", "" },
        { "edit.terrain_overlay bogus \"\"", "Unknown overlay 'bogus'", "" }
    };
    for (i = 0; i < (int32_t)(sizeof(steps) / sizeof(steps[0])); i ++) {
        out = box_command_run(world, s, steps[i][0], &error);
        test_bool(error, steps[i][2] != NULL);
        test_assert(strstr(out, steps[i][1]) != NULL);
        test_assert(error || !strcmp(out, steps[i][1]));
        ecs_os_free(out);
    }

    test_assert(ecs_lookup(world, "land.paint_dirt") == 0);

    ecs_fini(world);
    box_render_null_free(null);
    test_int(rmdir(dir), 0);
    ecs_os_free(dir);
}
