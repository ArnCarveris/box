/**
 * @file terrain/tile_edit.c
 * @brief Editing the grid text of a TileTerrain: painting with a brush, resizing, the tile under
 * a ray and the script functions the editor paints with.
 *
 * The text is edited line by line in place, so its whitespace and the indentation of its rows
 * stay as they were.
 */

#include "terrain.h"
#include "../app/watch.h"
#include "../texture/texture.h"
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/** Most tiles along an edge of a brush */
#define BOX_TILE_BRUSH_MAX (64)

/** Most columns or rows a resize makes */
#define BOX_TILE_GRID_MAX (4096)

/** The lines of a grid text */
typedef struct box_tile_lines_t {
    ecs_vec_t lines;        /**< char*, every line of the text without its newline */
    ecs_vec_t rows;         /**< int32_t, the index in lines of each line with a symbol */
    char fill;              /**< Symbol of the first kind, which pads short rows */
    int32_t columns;        /**< Symbols of the longest row */
} box_tile_lines_t;

/** Copy part of a string.
 *
 * @param start The first character
 * @param length Characters to copy
 * @return The copy, owned by the caller
 */
static char* box_tile_copy(
    const char *start,
    int32_t length)
{
    char *result = ecs_os_malloc(length + 1);
    ecs_os_memcpy(result, start, length);
    result[length] = '\0';

    return result;
}

/** Count the symbols of a line.
 *
 * @param line The line
 * @return Its symbols
 */
static int32_t box_tile_symbols(
    const char *line)
{
    int32_t result = 0;
    const char *ch;
    for (ch = line; *ch; ch ++) {
        result += !box_terrain_space(*ch);
    }

    return result;
}

/** Split the grid text of a TileTerrain into lines.
 *
 * @param g The lines to fill
 * @param t The terrain, NULL for an empty grid
 */
static void box_tile_lines_init(
    box_tile_lines_t *g,
    const TileTerrain *t)
{
    const char *text = t && t->tiles ? t->tiles : "";
    const TileKind *kinds = t ? ecs_vec_first(&t->kinds) : NULL;
    char first = kinds && ecs_vec_count(&t->kinds) ? kinds[0].symbol : '.';
    const char *start = text, *ch;
    ecs_vec_init_t(NULL, &g->lines, char*, 0);
    ecs_vec_init_t(NULL, &g->rows, int32_t, 0);
    g->fill = first && !box_terrain_space(first) && first != '\n' ? first : '.';
    g->columns = 0;
    for (ch = text; ; ch ++) {
        if (*ch == '\n' || !*ch) {
            char *line = box_tile_copy(start, (int32_t)(ch - start));
            int32_t symbols = box_tile_symbols(line);
            if (symbols) {
                *ecs_vec_append_t(NULL, &g->rows, int32_t) = ecs_vec_count(&g->lines);
                g->columns = symbols > g->columns ? symbols : g->columns;
            }

            *ecs_vec_append_t(NULL, &g->lines, char*) = line;
            start = ch + 1;
        }

        if (!*ch) {
            break;
        }
    }
}

/** Free the lines of a grid text.
 *
 * @param g The lines
 */
static void box_tile_lines_fini(
    box_tile_lines_t *g)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&g->lines); i ++) {
        ecs_os_free(*ecs_vec_get_t(&g->lines, char*, i));
    }

    ecs_vec_fini_t(NULL, &g->lines, char*);
    ecs_vec_fini_t(NULL, &g->rows, int32_t);
}

/** Join the lines of a grid text.
 *
 * @param g The lines
 * @return The text, owned by the caller
 */
static char* box_tile_lines_join(
    const box_tile_lines_t *g)
{
    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&g->lines); i ++) {
        if (i) {
            ecs_strbuf_appendch(&buf, '\n');
        }

        ecs_strbuf_appendstr(&buf, *ecs_vec_get_t(&g->lines, char*, i));
    }

    char *result = ecs_strbuf_get(&buf);

    return result ? result : ecs_os_strdup("");
}

/** Get the line of a row.
 *
 * @param g The lines
 * @param z The row
 * @return The line, which may be replaced
 */
static char** box_tile_row(
    box_tile_lines_t *g,
    int32_t z)
{
    return ecs_vec_get_t(&g->lines, char*, *ecs_vec_get_t(&g->rows, int32_t, z));
}

/** Set the symbol of a tile of a row, padding the row with the first kind up to it.
 *
 * @param g The lines
 * @param x The column
 * @param z The row
 * @param symbol The symbol
 */
static void box_tile_lines_set(
    box_tile_lines_t *g,
    int32_t x,
    int32_t z,
    char symbol)
{
    char **line = box_tile_row(g, z);
    int32_t len = ecs_os_strlen(*line), i, count = 0, last = -1, at = -1;
    for (i = 0; i < len; i ++) {
        if (!box_terrain_space((*line)[i])) {
            at = count == x ? i : at;
            last = i;
            count ++;
        }
    }

    if (at >= 0) {
        (*line)[at] = symbol;
    } else {
        int32_t pad = x - count;
        char *grown = ecs_os_malloc(len + pad + 2);
        ecs_os_memcpy(grown, *line, last + 1);
        ecs_os_memset(grown + last + 1, g->fill, pad);
        grown[last + 1 + pad] = symbol;
        ecs_os_memcpy(grown + last + 2 + pad, *line + last + 1, len - last);
        ecs_os_free(*line);
        *line = grown;
    }
}

/** Stamp a square brush at a tile.
 *
 * @param g The lines
 * @param x The column of the brush
 * @param z The row of the brush
 * @param size Tiles along an edge of the brush
 * @param symbol The symbol
 */
static void box_tile_lines_stamp(
    box_tile_lines_t *g,
    int32_t x,
    int32_t z,
    int32_t size,
    char symbol)
{
    int32_t rows = ecs_vec_count(&g->rows), bx, bz;
    for (bz = z - (size - 1) / 2; bz <= z + size / 2; bz ++) {
        for (bx = x - (size - 1) / 2; bx <= x + size / 2; bx ++) {
            if (bx >= 0 && bz >= 0 && bx < g->columns && bz < rows) {
                box_tile_lines_set(g, bx, bz, symbol);
            }
        }
    }
}

char* box_tile_terrain_paint(
    const TileTerrain *terrain,
    int32_t x0,
    int32_t z0,
    int32_t x1,
    int32_t z1,
    int32_t size,
    char symbol)
{
    box_tile_lines_t g;
    int32_t dx = x1 - x0, dz = z1 - z0, s;
    int32_t steps = abs(dx) > abs(dz) ? abs(dx) : abs(dz);
    int32_t n = size < 1 ? 1 : size > BOX_TILE_BRUSH_MAX ? BOX_TILE_BRUSH_MAX : size;
    box_tile_lines_init(&g, terrain);
    if (symbol && symbol != '\n' && !box_terrain_space(symbol)) {
        for (s = 0; s <= steps; s ++) {
            double f = steps ? (double)s / (double)steps : 0.0;
            box_tile_lines_stamp(&g, x0 + (int32_t)floor(dx * f + 0.5),
                z0 + (int32_t)floor(dz * f + 0.5), n, symbol);
        }
    }

    char *result = box_tile_lines_join(&g);
    box_tile_lines_fini(&g);

    return result;
}

/** Make a row hold a number of symbols: the symbols after them are cut and the first kind is
 * added up to them.
 *
 * @param g The lines
 * @param z The row
 * @param columns The symbols the row holds
 */
static void box_tile_lines_fit(
    box_tile_lines_t *g,
    int32_t z,
    int32_t columns)
{
    char **line = box_tile_row(g, z);
    int32_t count = box_tile_symbols(*line), i, seen = 0;
    if (count < columns) {
        box_tile_lines_set(g, columns - 1, z, g->fill);
    } else if (count > columns) {
        for (i = 0; (*line)[i]; i ++) {
            seen += !box_terrain_space((*line)[i]);
            if (seen == columns) {
                (*line)[i + 1] = '\0';
                break;
            }
        }
    }
}

/** Make a new row of the first kind.
 *
 * @param g The lines
 * @param indent The whitespace before the symbols
 * @param indent_len The characters of indent
 * @param columns The symbols of the row
 * @return The line, owned by the caller
 */
static char* box_tile_lines_new_row(
    const box_tile_lines_t *g,
    const char *indent,
    int32_t indent_len,
    int32_t columns)
{
    char *result = ecs_os_malloc(indent_len + columns + 1);
    ecs_os_memcpy(result, indent, indent_len);
    ecs_os_memset(result + indent_len, g->fill, columns);
    result[indent_len + columns] = '\0';

    return result;
}

/** Add rows of the first kind after the last row, with its indentation. A grid without rows
 * gets them on lines of their own.
 *
 * @param g The lines
 * @param count Rows to add
 * @param columns The symbols of a row
 */
static void box_tile_lines_grow(
    box_tile_lines_t *g,
    int32_t count,
    int32_t columns)
{
    int32_t rows = ecs_vec_count(&g->rows), i, indent_len = 0;
    int32_t at = rows ? *ecs_vec_get_t(&g->rows, int32_t, rows - 1) + 1 : 1;
    const char *last = rows ? *box_tile_row(g, rows - 1) : "";
    while (last[indent_len] && box_terrain_space(last[indent_len])) {
        indent_len ++;
    }

    if (at > ecs_vec_count(&g->lines)) {
        at = ecs_vec_count(&g->lines);
    }

    for (i = 0; i < count; i ++) {
        char *line = box_tile_lines_new_row(g, last, indent_len, columns);
        ecs_vec_append_t(NULL, &g->lines, char*);
        char **lines = ecs_vec_first(&g->lines);
        ecs_os_memmove(&lines[at + i + 1], &lines[at + i],
            (ecs_vec_count(&g->lines) - at - i - 1) * ECS_SIZEOF(char*));
        lines[at + i] = line;
    }

    if (!rows && count && at + count == ecs_vec_count(&g->lines)) {
        *ecs_vec_append_t(NULL, &g->lines, char*) = ecs_os_strdup("");
    }
}

char* box_tile_terrain_resize(
    const TileTerrain *terrain,
    int32_t columns,
    int32_t rows)
{
    box_tile_lines_t g;
    int32_t c = columns < 1 ? 1 : columns > BOX_TILE_GRID_MAX ? BOX_TILE_GRID_MAX : columns;
    int32_t r = rows < 1 ? 1 : rows > BOX_TILE_GRID_MAX ? BOX_TILE_GRID_MAX : rows;
    int32_t have, z;
    box_tile_lines_init(&g, terrain);
    have = ecs_vec_count(&g.rows);
    for (z = have - 1; z >= r; z --) {
        int32_t index = *ecs_vec_get_t(&g.rows, int32_t, z);
        ecs_os_free(*ecs_vec_get_t(&g.lines, char*, index));
        ecs_vec_remove_ordered_t(&g.lines, char*, index);
        ecs_vec_remove_last(&g.rows);
    }

    for (z = 0; z < ecs_vec_count(&g.rows); z ++) {
        box_tile_lines_fit(&g, z, c);
    }

    if (r > have) {
        box_tile_lines_grow(&g, r - have, c);
    }

    char *result = box_tile_lines_join(&g);
    box_tile_lines_fini(&g);

    return result;
}

/** Get the TileTerrain and the world transform of a terrain entity.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param buf Receives a transform that is computed
 * @param out Receives the TileTerrain, NULL without one
 * @return The world transform, NULL without one
 */
static const WorldTransform* box_tile_terrain_frame(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    WorldTransform *buf,
    const TileTerrain **out)
{
    bool alive = terrain && ecs_is_alive(world, terrain);
    *out = alive ? ecs_get(world, terrain, TileTerrain) : NULL;

    return alive ? box_transform_world(world, terrain, buf) : NULL;
}

bool box_tile_terrain_cell(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    const vec3 origin,
    const vec3 dir,
    TileCell *out)
{
    WorldTransform buf;
    const TileTerrain *t;
    const WorldTransform *wt = box_tile_terrain_frame(world, terrain, &buf, &t);
    ecs_os_memset_t(out, 0, TileCell);
    if (t && wt && fabsf(glm_mat3_det(ECS_CONST_CAST(vec3*, wt->basis))) > FLT_MIN) {
        vec3 rel, normal, hit, local;
        mat3 inverse;
        int32_t i, columns, rows;
        for (i = 0; i < 3; i ++) {
            rel[i] = (float)((double)origin[i] - wt->position[i]);
        }

        glm_vec3_cross(ECS_CONST_CAST(float*, wt->basis[2]), ECS_CONST_CAST(float*, wt->basis[0]),
            normal);
        float denom = glm_vec3_dot(ECS_CONST_CAST(float*, dir), normal);
        float along = fabsf(denom) > 1e-12f ? -glm_vec3_dot(rel, normal) / denom : -1.0f;
        float len = glm_vec3_norm(ECS_CONST_CAST(float*, dir)), ground = 0.0f;
        if (ecs_id(Terrain) && ecs_has(world, terrain, Terrain) && len > 0.0f &&
            box_terrain_entity_ray(world, terrain, origin, dir, &ground))
        {
            along = ground / len;
        }

        if (along >= 0.0f && isfinite(along)) {
            float size = box_tile_terrain_size(t);
            glm_vec3_muladds(ECS_CONST_CAST(float*, dir), along, rel);
            glm_vec3_copy(rel, hit);
            glm_mat3_inv(ECS_CONST_CAST(vec3*, wt->basis), inverse);
            glm_mat3_mulv(inverse, hit, local);
            box_terrain_dims(t->tiles, &columns, &rows);
            out->valid = true;
            out->x = (int32_t)floorf(local[0] / size + (float)columns * 0.5f);
            out->z = (int32_t)floorf(local[2] / size + (float)rows * 0.5f);
            out->inside = out->x >= 0 && out->z >= 0 && out->x < columns && out->z < rows;
        }
    }

    return out->valid && out->inside;
}

void box_tile_terrain_point(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    float x,
    float z,
    vec3 out)
{
    WorldTransform buf;
    const TileTerrain *t;
    const WorldTransform *wt = box_tile_terrain_frame(world, terrain, &buf, &t);
    vec3 local = { 0, 0, 0 }, turned;
    int32_t i, columns, rows;
    if (t) {
        float size = box_tile_terrain_size(t);
        box_terrain_dims(t->tiles, &columns, &rows);
        local[0] = (x - (float)columns * 0.5f) * size;
        local[2] = (z - (float)rows * 0.5f) * size;
    }

    glm_vec3_zero(out);
    if (wt) {
        glm_mat3_mulv(ECS_CONST_CAST(vec3*, wt->basis), local, turned);
        for (i = 0; i < 3; i ++) {
            out[i] = (float)(wt->position[i] + (double)turned[i]);
        }
    }

    if (wt && ecs_id(Terrain) && ecs_has(world, terrain, Terrain)) {
        double origin[3];
        float height;
        box_terrain_origin(world, terrain, origin);
        if (box_terrain_height(world, terrain, (double)out[0] - origin[0],
            (double)out[2] - origin[2], &height))
        {
            out[1] = (float)(origin[1] + (double)height);
        }
    }
}

char* box_tile_terrain_image(
    const char *path,
    const char *symbols)
{
    char *file = path ? box_file_locate(path) : NULL;
    int64_t size = 0;
    uint8_t *data = file ? box_file_read(file, 0, &size) : NULL;
    int32_t width = 0, height = 0, x, z;
    int32_t count = symbols ? ecs_os_strlen(symbols) : 0;
    uint8_t *pixels = data && size > 0 && size <= INT32_MAX ? box_texture_decode_memory(data,
        (int32_t)size, 4, false, &width, &height) : NULL;
    char *result = NULL;
    if (!pixels || !count) {
        ecs_err("box.terrain.image_tiles: %s '%s'", count ? "cannot read image" : "no symbols",
            path ? path : "");
        result = ecs_os_strdup("");
        goto done;
    }

    int32_t unknown = -1;
    result = ecs_os_malloc((ecs_size_t)(width + 1) * height + 1);
    char *out = result;
    for (z = 0; z < height; z ++) {
        for (x = 0; x < width; x ++) {
            int32_t k = pixels[((int64_t)z * width + x) * 4];
            unknown = k >= count && unknown < 0 ? k : unknown;
            *out ++ = symbols[k < count ? k : 0];
        }

        *out ++ = '\n';
    }

    *out = '\0';
    if (unknown >= 0) {
        ecs_err("box.terrain.image_tiles: '%s' has index %d, the symbols have %d", path,
            unknown, count);
    }

done:
    ecs_os_free(pixels);
    ecs_os_free(data);
    ecs_os_free(file);

    return result;
}

/** box.terrain.image_tiles(path, symbols): the grid text of an index image.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The path and the symbols
 * @param result Receives the text
 */
static void box_tile_fn_image(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)ctx;
    (void)argc;
    *(char**)result->ptr = box_tile_terrain_image(*(char**)argv[0].ptr, *(char**)argv[1].ptr);
}

/** Get the terrain argument of a script function and report its TileTerrain as read.
 *
 * @param ctx The call context
 * @param argv The arguments, the terrain first
 * @return The TileTerrain of the terrain, NULL without one
 */
static const TileTerrain* box_tile_fn_terrain(
    const ecs_function_ctx_t *ctx,
    const ecs_value_t *argv)
{
    ecs_entity_t e = *(const ecs_entity_t*)argv[0].ptr;
    bool alive = e && ecs_is_alive(ctx->world, e);
    if (alive) {
        ecs_function_read(ctx, e, ecs_id(TileTerrain));
        ecs_function_read(ctx, e, ecs_id(WorldTransform));
    }

    return alive ? ecs_get(ctx->world, e, TileTerrain) : NULL;
}

/** box.terrain.paint(terrain, x0, z0, x1, z1, size, symbol): the grid text with a brush moved
 * along a line of tiles, empty without a TileTerrain.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the text
 */
static void box_tile_fn_paint(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const TileTerrain *t = box_tile_fn_terrain(ctx, argv);
    const char *symbol = *(const char**)argv[6].ptr;
    (void)argc;
    *(char**)result->ptr = t ? box_tile_terrain_paint(t, *(const int32_t*)argv[1].ptr,
        *(const int32_t*)argv[2].ptr, *(const int32_t*)argv[3].ptr, *(const int32_t*)argv[4].ptr,
        *(const int32_t*)argv[5].ptr, symbol ? symbol[0] : '\0') : ecs_os_strdup("");
}

/** box.terrain.resize(terrain, columns, rows): the grid text with a number of columns and rows,
 * empty without a TileTerrain.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the text
 */
static void box_tile_fn_resize(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const TileTerrain *t = box_tile_fn_terrain(ctx, argv);
    (void)argc;
    *(char**)result->ptr = t ? box_tile_terrain_resize(t, *(const int32_t*)argv[1].ptr,
        *(const int32_t*)argv[2].ptr) : ecs_os_strdup("");
}

/** box.terrain.columns(terrain): the columns of the grid, 0 without a TileTerrain.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The terrain
 * @param result Receives the columns
 */
static void box_tile_fn_columns(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const TileTerrain *t = box_tile_fn_terrain(ctx, argv);
    int32_t columns = 0, rows = 0;
    (void)argc;
    if (t) {
        box_terrain_dims(t->tiles, &columns, &rows);
    }

    *(int32_t*)result->ptr = columns;
}

/** box.terrain.rows(terrain): the rows of the grid, 0 without a TileTerrain.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The terrain
 * @param result Receives the rows
 */
static void box_tile_fn_rows(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const TileTerrain *t = box_tile_fn_terrain(ctx, argv);
    int32_t columns = 0, rows = 0;
    (void)argc;
    if (t) {
        box_terrain_dims(t->tiles, &columns, &rows);
    }

    *(int32_t*)result->ptr = rows;
}

/** box.terrain.tile_ray(terrain, origin, dir): the tile where a ray meets the grid.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The terrain, the origin and the direction of the ray
 * @param result Receives the TileCell
 */
static void box_tile_fn_ray(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    box_tile_fn_terrain(ctx, argv);
    box_tile_terrain_cell(ctx->world, *(const ecs_entity_t*)argv[0].ptr, argv[1].ptr,
        argv[2].ptr, result->ptr);
}

/** box.terrain.tile_point(terrain, x, z): the world position of a point of the grid in tiles.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The terrain, x and z
 * @param result Receives the position
 */
static void box_tile_fn_point(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    box_tile_fn_terrain(ctx, argv);
    box_tile_terrain_point(ctx->world, *(const ecs_entity_t*)argv[0].ptr,
        *(const float*)argv[1].ptr, *(const float*)argv[2].ptr, result->ptr);
}

void box_tile_terrain_edit_import(
    ecs_world_t *world)
{
    ecs_entity_t module = ecs_get_scope(world);
    ecs_function_init(world, &(ecs_function_desc_t){
        .name = "paint", .parent = module, .return_type = ecs_id(ecs_string_t),
        .params = {
            { "terrain", ecs_id(ecs_entity_t) }, { "x0", ecs_id(ecs_i32_t) },
            { "z0", ecs_id(ecs_i32_t) }, { "x1", ecs_id(ecs_i32_t) }, { "z1", ecs_id(ecs_i32_t) },
            { "size", ecs_id(ecs_i32_t) }, { "symbol", ecs_id(ecs_string_t) }
        },
        .callback = box_tile_fn_paint, .reactive = true
    });

    ecs_function_init(world, &(ecs_function_desc_t){
        .name = "resize", .parent = module, .return_type = ecs_id(ecs_string_t),
        .params = {
            { "terrain", ecs_id(ecs_entity_t) }, { "columns", ecs_id(ecs_i32_t) },
            { "rows", ecs_id(ecs_i32_t) }
        },
        .callback = box_tile_fn_resize, .reactive = true
    });

    ecs_function_init(world, &(ecs_function_desc_t){
        .name = "image_tiles", .parent = module, .return_type = ecs_id(ecs_string_t),
        .params = {{ "path", ecs_id(ecs_string_t) }, { "symbols", ecs_id(ecs_string_t) }},
        .callback = box_tile_fn_image
    });

    ecs_function_init(world, &(ecs_function_desc_t){
        .name = "columns", .parent = module, .return_type = ecs_id(ecs_i32_t),
        .params = {{ "terrain", ecs_id(ecs_entity_t) }},
        .callback = box_tile_fn_columns, .reactive = true
    });

    ecs_function_init(world, &(ecs_function_desc_t){
        .name = "rows", .parent = module, .return_type = ecs_id(ecs_i32_t),
        .params = {{ "terrain", ecs_id(ecs_entity_t) }},
        .callback = box_tile_fn_rows, .reactive = true
    });

    ecs_function_init(world, &(ecs_function_desc_t){
        .name = "tile_ray", .parent = module, .return_type = ecs_id(TileCell),
        .params = {
            { "terrain", ecs_id(ecs_entity_t) }, { "origin", ecs_id(vec3) },
            { "dir", ecs_id(vec3) }
        },
        .callback = box_tile_fn_ray, .reactive = true
    });

    ecs_function_init(world, &(ecs_function_desc_t){
        .name = "tile_point", .parent = module, .return_type = ecs_id(vec3),
        .params = {
            { "terrain", ecs_id(ecs_entity_t) }, { "x", ecs_id(ecs_f32_t) },
            { "z", ecs_id(ecs_f32_t) }
        },
        .callback = box_tile_fn_point, .reactive = true
    });
}
