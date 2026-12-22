/**
 * @file TileTerrain.c
 * @brief Tests for the TileTerrain shape: the grid image its text makes and its plane mesh.
 */

#include <box.h>
#include <bake_test.h>
#include "texture.h"
#include "tile_terrain.h"
#include "mesh_cache.h"
#include <math.h>

void TileTerrain_grid_pixels(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, TileTerrain, {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}, {'#', 0}, {'~', 0}),
        .tiles = "\n  .#~\n  ##\n"});

    const TileTerrainGrid *grid = ecs_get(world, e, TileTerrainGrid);
    test_assert(grid != NULL);
    test_int(grid->columns, 3);
    test_int(grid->rows, 2);
    test_assert(ecs_has_pair(world, grid->texture, EcsChildOf, e));
    const TexturePixels *pixels = ecs_get(world, grid->texture, TexturePixels);
    test_assert(pixels != NULL);
    test_int(pixels->width, 3);
    test_int(pixels->height, 2);
    test_bool(pixels->single_channel, true);
    static const uint8_t expect[6] = { 0, 1, 2, 1, 1, 0 };
    int32_t i;
    for (i = 0; i < 6; i ++) {
        test_int(pixels->pixels[i], expect[i]);
    }

    ecs_fini(world);
}

void TileTerrain_whitespace_ignored(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, TileTerrain, {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}, {'#', 0}, {'~', 0}),
        .tiles = " . # \n\n\t~ ~ ~\r\n"});

    const TileTerrainGrid *grid = ecs_get(world, e, TileTerrainGrid);
    test_assert(grid != NULL);
    test_int(grid->columns, 3);
    test_int(grid->rows, 2);
    const TexturePixels *pixels = ecs_get(world, grid->texture, TexturePixels);
    test_assert(pixels != NULL);
    static const uint8_t expect[6] = { 0, 1, 0, 2, 2, 2 };
    int32_t i;
    for (i = 0; i < 6; i ++) {
        test_int(pixels->pixels[i], expect[i]);
    }

    ecs_fini(world);
}

void TileTerrain_unknown_symbol(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);
    ecs_log_set_level(-4);
    ecs_set(world, e, TileTerrain, {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}, {'#', 0}),
        .tiles = "#a\n.#"});

    const TileTerrainGrid *grid = ecs_get(world, e, TileTerrainGrid);
    test_assert(grid != NULL);
    test_int(grid->columns, 2);
    test_int(grid->rows, 2);
    const TexturePixels *pixels = ecs_get(world, grid->texture, TexturePixels);
    test_assert(pixels != NULL);
    static const uint8_t expect[4] = { 1, 0, 0, 1 };
    int32_t i;
    for (i = 0; i < 4; i ++) {
        test_int(pixels->pixels[i], expect[i]);
    }

    ecs_fini(world);
}

void TileTerrain_shape_scale(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, TileTerrain, {.size = 2,
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}),
        .tiles = "...\n..."});

    const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
    test_assert(sm != NULL);
    test_flt(sm->scale[0], 6.0f);
    test_flt(sm->scale[1], 1.0f);
    test_flt(sm->scale[2], 4.0f);
    const box_mesh_t *mesh = box_mesh_cache_get(cache, sm->mesh);
    test_assert(mesh != NULL);
    test_int(mesh->vertex_count, 4);
    int32_t i;
    for (i = 0; i < mesh->vertex_count; i ++) {
        const box_vertex_t *v = &mesh->vertices[i];
        test_flt(v->position[1], 0.0f);
        test_flt(v->normal[0], 0.0f);
        test_flt(v->normal[1], 1.0f);
        test_flt(v->normal[2], 0.0f);
        test_flt(v->uv[0], v->position[0] + 0.5f);
        test_flt(v->uv[1], v->position[2] + 0.5f);
    }

    for (i = 0; i < mesh->index_count; i += 3) {
        const box_vertex_t *a = &mesh->vertices[mesh->indices[i]];
        const box_vertex_t *b = &mesh->vertices[mesh->indices[i + 1]];
        const box_vertex_t *c = &mesh->vertices[mesh->indices[i + 2]];
        vec3 ab, ac, face;
        glm_vec3_sub((float*)b->position, (float*)a->position, ab);
        glm_vec3_sub((float*)c->position, (float*)a->position, ac);
        glm_vec3_cross(ab, ac, face);
        test_assert(face[1] > 0.0f);
    }

    ecs_fini(world);
}

void TileTerrain_size_default(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, TileTerrain, {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}),
        .tiles = "...\n..."});

    const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
    test_assert(sm != NULL);
    test_flt(sm->scale[0], 3.0f);
    test_flt(sm->scale[1], 1.0f);
    test_flt(sm->scale[2], 2.0f);

    ecs_fini(world);
}

void TileTerrain_set_again(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, TileTerrain, {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}, {'#', 0}),
        .tiles = "..\n.."});
    ecs_entity_t texture = ecs_get(world, e, TileTerrainGrid)->texture;

    ecs_set(world, e, TileTerrain, {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}, {'#', 0}),
        .tiles = "#.#"});

    const TileTerrainGrid *grid = ecs_get(world, e, TileTerrainGrid);
    test_assert(grid->texture == texture);
    test_int(grid->columns, 3);
    test_int(grid->rows, 1);
    const TexturePixels *pixels = ecs_get(world, texture, TexturePixels);
    test_int(pixels->width, 3);
    test_int(pixels->height, 1);
    test_int(pixels->pixels[0], 1);
    test_int(pixels->pixels[1], 0);
    test_int(pixels->pixels[2], 1);
    const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
    test_flt(sm->scale[0], 3.0f);
    test_flt(sm->scale[2], 1.0f);

    ecs_fini(world);
}

void TileTerrain_texture_ready(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, TileTerrain, {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}, {'#', 0}),
        .tiles = ".#.\n#.#"});
    ecs_entity_t texture = ecs_get(world, e, TileTerrainGrid)->texture;
    ecs_progress(world, 0);

    const Texture *size = ecs_get(world, texture, Texture);
    test_assert(size != NULL);
    test_int(size->width, 3);
    test_int(size->height, 2);
    const TextureStatus *status = ecs_get(world, texture, TextureStatus);
    test_assert(status != NULL);
    test_int(status->state, LoadReady);
    box_textures_t *t = box_textures_get(world);
    box_texture_t *entry = box_texture_entry(t, texture);
    test_assert(entry != NULL);
    test_bool(entry->single_channel, true);
    test_int(entry->width, 3);
    test_int(entry->height, 2);
    test_int(entry->pixels[1], 1);
    test_int(entry->pixels[3], 1);

    ecs_fini(world);
}

void TileTerrain_remove_deletes_grid(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, TileTerrain, {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}),
        .tiles = ".."});
    ecs_entity_t texture = ecs_get(world, e, TileTerrainGrid)->texture;
    test_assert(ecs_is_alive(world, texture));

    ecs_remove(world, e, TileTerrain);
    test_assert(!ecs_is_alive(world, texture));
    test_assert(!ecs_has(world, e, TileTerrainGrid));
    box_textures_t *t = box_textures_get(world);
    test_assert(box_texture_entry(t, texture) == NULL);

    ecs_fini(world);
}

void TileTerrain_delete_releases_grid(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, TileTerrain, {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}),
        .tiles = ".."});
    ecs_entity_t texture = ecs_get(world, e, TileTerrainGrid)->texture;
    box_textures_t *t = box_textures_get(world);
    test_assert(box_texture_entry(t, texture) != NULL);

    ecs_delete(world, e);
    test_assert(!ecs_is_alive(world, texture));
    test_assert(box_texture_entry(t, texture) == NULL);

    ecs_fini(world);
}

void TileTerrain_script(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "test",
        "using box.tiles\n"
        "grass {}\n"
        "road {}\n"
        "terrain {\n"
        "  TileTerrain: {size: 0.5, kinds: [{'.', grass}, {'#', road}], tiles: `\n"
        "    ..#\n"
        "    .##\n"
        "  `}\n"
        "}\n", NULL) == 0);

    ecs_entity_t e = ecs_lookup(world, "terrain");
    test_assert(e != 0);
    const TileTerrain *terrain = ecs_get(world, e, TileTerrain);
    test_assert(terrain != NULL);
    test_flt(terrain->size, 0.5f);
    test_int(ecs_vec_count(&terrain->kinds), 2);
    test_assert(ecs_vec_get_t(&terrain->kinds, TileKind, 1)->symbol == '#');
    test_assert(ecs_vec_get_t(&terrain->kinds, TileKind, 1)->textures ==
        ecs_lookup(world, "road"));
    const TileTerrainGrid *grid = ecs_get(world, e, TileTerrainGrid);
    test_int(grid->columns, 3);
    test_int(grid->rows, 2);
    const TexturePixels *pixels = ecs_get(world, grid->texture, TexturePixels);
    static const uint8_t expect[6] = { 0, 0, 1, 0, 1, 1 };
    int32_t i;
    for (i = 0; i < 6; i ++) {
        test_int(pixels->pixels[i], expect[i]);
    }

    const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
    test_flt(sm->scale[0], 1.5f);
    test_flt(sm->scale[2], 1.0f);

    ecs_fini(world);
}

void TileTerrain_paint_tile(void) {
    ecs_world_t *world = ecs_init();
    TileTerrain t = {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}, {'#', 0}),
        .tiles = "...\n...\n..."};

    char *text = box_tile_terrain_paint(&t, 1, 1, 1, 1, 1, '#');
    test_str(text, "...\n.#.\n...");
    ecs_os_free(text);

    ecs_fini(world);
}

void TileTerrain_paint_brush(void) {
    ecs_world_t *world = ecs_init();
    TileTerrain t = {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}, {'#', 0}),
        .tiles = "....\n....\n....\n...."};

    char *text = box_tile_terrain_paint(&t, 1, 1, 1, 1, 2, '#');
    test_str(text, "....\n.##.\n.##.\n....");
    ecs_os_free(text);

    text = box_tile_terrain_paint(&t, 1, 1, 1, 1, 3, '#');
    test_str(text, "###.\n###.\n###.\n....");
    ecs_os_free(text);

    ecs_fini(world);
}

void TileTerrain_paint_line(void) {
    ecs_world_t *world = ecs_init();
    TileTerrain t = {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}, {'#', 0}),
        .tiles = ".....\n.....\n....."};

    char *text = box_tile_terrain_paint(&t, 0, 0, 4, 2, 1, '#');
    test_str(text, "#....\n.##..\n...##");
    ecs_os_free(text);

    ecs_fini(world);
}

void TileTerrain_paint_edge(void) {
    ecs_world_t *world = ecs_init();
    TileTerrain t = {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}, {'#', 0}),
        .tiles = "...\n...\n..."};

    char *text = box_tile_terrain_paint(&t, 0, 0, 0, 0, 3, '#');
    test_str(text, "##.\n##.\n...");
    ecs_os_free(text);

    text = box_tile_terrain_paint(&t, 5, 5, 6, 7, 1, '#');
    test_str(text, "...\n...\n...");
    ecs_os_free(text);

    text = box_tile_terrain_paint(&t, 1, 1, 1, 1, 1, ' ');
    test_str(text, "...\n...\n...");
    ecs_os_free(text);

    ecs_fini(world);
}

void TileTerrain_paint_keeps_layout(void) {
    ecs_world_t *world = ecs_init();
    TileTerrain t = {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}, {'#', 0}),
        .tiles = "\n    . . .\n\n    . . .\n  "};

    char *text = box_tile_terrain_paint(&t, 2, 0, 1, 1, 1, '#');
    test_str(text, "\n    . . #\n\n    . # .\n  ");
    ecs_os_free(text);

    ecs_fini(world);
}

void TileTerrain_paint_short_row(void) {
    ecs_world_t *world = ecs_init();
    TileTerrain t = {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}, {'#', 0}),
        .tiles = "  ....\n  .\n"};

    char *text = box_tile_terrain_paint(&t, 2, 1, 2, 1, 1, '#');
    test_str(text, "  ....\n  ..#\n");
    ecs_os_free(text);

    ecs_fini(world);
}

void TileTerrain_resize_grow(void) {
    ecs_world_t *world = ecs_init();
    TileTerrain t = {
        .kinds = BOX_VEC_VIEW(TileKind, {'~', 0}, {'#', 0}),
        .tiles = "\n    ~#\n    #~\n  "};

    char *text = box_tile_terrain_resize(&t, 3, 4);
    test_str(text, "\n    ~#~\n    #~~\n    ~~~\n    ~~~\n  ");
    ecs_os_free(text);

    ecs_fini(world);
}

void TileTerrain_resize_shrink(void) {
    ecs_world_t *world = ecs_init();
    TileTerrain t = {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}, {'#', 0}),
        .tiles = "\n  .#.\n  #.#\n  ...\n"};

    char *text = box_tile_terrain_resize(&t, 2, 2);
    test_str(text, "\n  .#\n  #.\n");
    ecs_os_free(text);

    text = box_tile_terrain_resize(&t, 0, 0);
    test_str(text, "\n  .\n");
    ecs_os_free(text);

    ecs_fini(world);
}

void TileTerrain_resize_empty(void) {
    ecs_world_t *world = ecs_init();
    TileTerrain t = {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}, {'#', 0}),
        .tiles = NULL};

    char *text = box_tile_terrain_resize(&t, 2, 2);
    test_str(text, "\n..\n..\n");
    ecs_os_free(text);

    ecs_fini(world);
}

void TileTerrain_cell_ray(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, TileTerrain, {
        .size = 2,
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}),
        .tiles = "....\n....\n...."});
    ecs_progress(world, 0);

    TileCell cell;
    test_bool(box_tile_terrain_cell(world, e, (vec3){-3.5f, 10, -2.5f}, (vec3){0, -1, 0}, &cell),
        true);
    test_bool(cell.valid, true);
    test_bool(cell.inside, true);
    test_int(cell.x, 0);
    test_int(cell.z, 0);

    test_bool(box_tile_terrain_cell(world, e, (vec3){0.5f, 4, 4}, (vec3){0, -2, -2}, &cell),
        true);
    test_int(cell.x, 2);
    test_int(cell.z, 1);

    test_bool(box_tile_terrain_cell(world, e, (vec3){5, 1, 0}, (vec3){0, -1, 0}, &cell), false);
    test_bool(cell.valid, true);
    test_bool(cell.inside, false);
    test_int(cell.x, 4);

    ecs_fini(world);
}

void TileTerrain_cell_transformed(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {10, 2, 0});
    ecs_set(world, e, Rotation, {0, (float)GLM_PI_2, 0});
    ecs_set(world, e, TileTerrain, {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}, {'#', 0}),
        .tiles = "..\n..\n..\n.."});
    ecs_progress(world, 0);

    TileCell cell;
    vec3 p;
    box_tile_terrain_point(world, e, 0.5f, 3.5f, p);
    test_flt(p[1], 2.0f);
    test_bool(box_tile_terrain_cell(world, e, (vec3){p[0], 5, p[2]}, (vec3){0, -1, 0}, &cell),
        true);
    test_int(cell.x, 0);
    test_int(cell.z, 3);

    box_tile_terrain_point(world, e, 1.5f, 0.5f, p);
    test_bool(box_tile_terrain_cell(world, e, (vec3){p[0], 5, p[2]}, (vec3){0, -1, 0}, &cell),
        true);
    test_int(cell.x, 1);
    test_int(cell.z, 0);

    ecs_fini(world);
}

void TileTerrain_cell_miss(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, TileTerrain, {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}),
        .tiles = ".."});
    ecs_progress(world, 0);

    TileCell cell;
    test_bool(box_tile_terrain_cell(world, e, (vec3){0, 1, 0}, (vec3){0, 1, 0}, &cell), false);
    test_bool(cell.valid, false);
    test_bool(box_tile_terrain_cell(world, e, (vec3){0, 1, 0}, (vec3){1, 0, 0}, &cell), false);
    test_bool(cell.valid, false);

    ecs_entity_t plain = ecs_new(world);
    ecs_set(world, plain, Position, {0, 0, 0});
    ecs_progress(world, 0);
    test_bool(box_tile_terrain_cell(world, plain, (vec3){0, 1, 0}, (vec3){0, -1, 0}, &cell),
        false);
    test_bool(cell.valid, false);
    test_bool(box_tile_terrain_cell(world, 0, (vec3){0, 1, 0}, (vec3){0, -1, 0}, &cell), false);
    test_bool(cell.valid, false);

    ecs_fini(world);
}

void TileTerrain_point(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {1, 2, 3});
    ecs_set(world, e, TileTerrain, {
        .size = 0.5f,
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}),
        .tiles = "....\n...."});
    ecs_progress(world, 0);

    vec3 p;
    box_tile_terrain_point(world, e, 0, 0, p);
    test_flt(p[0], 0.0f);
    test_flt(p[1], 2.0f);
    test_flt(p[2], 2.5f);
    box_tile_terrain_point(world, e, 4, 2, p);
    test_flt(p[0], 2.0f);
    test_flt(p[2], 3.5f);

    ecs_fini(world);
}

void TileTerrain_script_functions(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "test",
        "using box.tiles\n"
        "using box.transform\n"
        "grass {}\n"
        "road {}\n"
        "terrain {\n"
        "  Position: {0, 0, 0}\n"
        "  TileTerrain: {kinds: [{'.', grass}, {'#', road}], tiles: `\n"
        "    ...\n"
        "    ...\n"
        "  `}\n"
        "}\n", NULL) == 0);
    ecs_progress(world, 0);

    char *text = NULL;
    ecs_value_t v = { .type = ecs_id(ecs_string_t), .ptr = &text };
    test_assert(ecs_expr_run(world, "box.tiles.paint(terrain, 0, 0, 2, 0, 1, \"#\")", &v,
        NULL));
    test_str(text, "\n    ###\n    ...\n  ");
    test_assert(ecs_expr_run(world, "box.tiles.resize(terrain, 2, 3)", &v, NULL));
    test_str(text, "\n    ..\n    ..\n    ..\n  ");
    ecs_os_free(text);

    int32_t n = 0;
    ecs_value_t i = { .type = ecs_id(ecs_i32_t), .ptr = &n };
    test_assert(ecs_expr_run(world, "box.tiles.columns(terrain)", &i, NULL));
    test_int(n, 3);
    test_assert(ecs_expr_run(world, "box.tiles.rows(terrain)", &i, NULL));
    test_int(n, 2);

    TileCell cell = {0};
    ecs_value_t c = { .type = ecs_id(TileCell), .ptr = &cell };
    test_assert(ecs_expr_run(world,
        "box.tiles.ray(terrain, {1.2, 3, 0.5}, {0, -1, 0})", &c, NULL));
    test_bool(cell.valid, true);
    test_bool(cell.inside, true);
    test_int(cell.x, 2);
    test_int(cell.z, 1);

    vec3 p = {0};
    ecs_value_t pv = { .type = ecs_id(vec3), .ptr = p };
    test_assert(ecs_expr_run(world, "box.tiles.point(terrain, 3, 2)", &pv, NULL));
    test_flt(p[0], 1.5f);
    test_flt(p[2], 1.0f);

    ecs_fini(world);
}

void TileTerrain_pick(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 1, 0});
    ecs_set(world, e, TileTerrain, {
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}, {'#', 0}),
        .tiles = "..#.\n.##."});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    PickHit hit;
    test_bool(box_pick_ray(world, 0, (vec3){1.2f, 5, 0.3f}, (vec3){0, -1, 0}, 0, 0, &hit), true);
    test_uint(hit.entity, e);
    test_assert(fabsf(hit.point[1] - 1.0f) < 0.001f);
    test_assert(fabsf(hit.point[0] - 1.2f) < 0.001f);

    test_bool(box_pick_ray(world, 0, (vec3){3, 5, 0}, (vec3){0, -1, 0}, 0, 0, &hit), false);
    test_uint(hit.entity, 0);

    ecs_fini(world);
}

void TileTerrain_image_tiles(void) {
    ecs_world_t *world = ecs_init();
    char *text = box_tile_terrain_image("test/assets/textures/kind_index.png", ".#~");
    test_str(text, ".#~\n~##\n");
    ecs_os_free(text);

    ecs_log_set_level(-4);
    text = box_tile_terrain_image("test/assets/textures/kind_index.png", ".#");
    test_str(text, ".#.\n.##\n");
    ecs_os_free(text);
    text = box_tile_terrain_image("test/assets/textures/no_such_file.png", ".#");
    test_str(text, "");
    ecs_os_free(text);
    ecs_fini(world);
}

void TileTerrain_image_script(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "test",
        "using box.tiles\n"
        "grass {}\n"
        "road {}\n"
        "water {}\n"
        "terrain {\n"
        "  TileTerrain: {size: 2, kinds: [{'.', grass}, {'#', road}, {'~', water}],\n"
        "    tiles: image(\"test/assets/textures/kind_index.png\", \".#~\")}\n"
        "}\n", NULL) == 0);

    ecs_entity_t e = ecs_lookup(world, "terrain");
    const TileTerrainGrid *grid = ecs_get(world, e, TileTerrainGrid);
    test_assert(grid != NULL);
    test_int(grid->columns, 3);
    test_int(grid->rows, 2);
    const TexturePixels *pixels = ecs_get(world, grid->texture, TexturePixels);
    static const uint8_t expect[6] = { 0, 1, 2, 2, 1, 1 };
    int32_t i;
    for (i = 0; i < 6; i ++) {
        test_int(pixels->pixels[i], expect[i]);
    }

    char *painted = box_tile_terrain_paint(ecs_get(world, e, TileTerrain), 0, 1, 0, 1, 1, '.');
    test_str(painted, ".#~\n.##\n");
    ecs_os_free(painted);

    ecs_fini(world);
}

void TileTerrain_many_kinds(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    static const char symbols[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUV";
    ecs_vec_t kinds;
    char tiles[BOX_TILE_TERRAIN_KINDS + 1];
    int32_t i;
    test_int(BOX_TILE_TERRAIN_KINDS, 48);
    ecs_vec_init_t(NULL, &kinds, TileKind, BOX_TILE_TERRAIN_KINDS);
    for (i = 0; i < BOX_TILE_TERRAIN_KINDS; i ++) {
        *ecs_vec_append_t(NULL, &kinds, TileKind) =
            (TileKind){ symbols[BOX_TILE_TERRAIN_KINDS - 1 - i], 0 };
        tiles[i] = symbols[i];
    }

    tiles[BOX_TILE_TERRAIN_KINDS] = '\0';
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, TileTerrain, { .kinds = kinds, .tiles = tiles });
    ecs_vec_fini_t(NULL, &kinds, TileKind);

    const TileTerrainGrid *grid = ecs_get(world, e, TileTerrainGrid);
    test_int(grid->columns, BOX_TILE_TERRAIN_KINDS);
    const TexturePixels *pixels = ecs_get(world, grid->texture, TexturePixels);
    for (i = 0; i < BOX_TILE_TERRAIN_KINDS; i ++) {
        test_int(pixels->pixels[i], BOX_TILE_TERRAIN_KINDS - 1 - i);
    }

    ecs_fini(world);
}
