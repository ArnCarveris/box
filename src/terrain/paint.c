/**
 * @file terrain/paint.c
 * @brief The painted masks of a TerrainPaint: sparse tiles of BOX_TERRAIN_PAINT_SIZE meters with
 * four masks that the strokes write, the image of all of them the areas that it shapes read, and
 * their files, one PNG per tile in the folder of the paint.
 *
 * The image holds a table of the tiles over their bounds, a texel per tile with its slot plus one
 * in red (high) and green (low), 0 for none, and below the table the texels of the tiles, slot
 * by slot in rows of per_row tiles (TerrainPaintNode).
 */

#include "tileset.h"
#include "../texture/texture.h"
#include "../app/watch.h"
#include "../posix.h"
#include <math.h>
#include <stb_image_write.h>
#include <sys/stat.h>
#include <unistd.h>

/** Texels of a tile of a paint, four masks each */
#define BOX_TERRAIN_PAINT_BYTES (BOX_TERRAIN_PAINT_TEXELS * BOX_TERRAIN_PAINT_TEXELS * 4)

/** Meters between the texels of a paint */
#define BOX_TERRAIN_PAINT_SPACING \
    ((double)BOX_TERRAIN_PAINT_SIZE / (double)BOX_TERRAIN_PAINT_TEXELS)

/** Most texels along an edge of the image of a paint, the default limit of WebGPU */
#define BOX_TERRAIN_PAINT_IMAGE_MAX (8192)

/** A tile of the masks of a paint */
typedef struct box_terrain_paint_tile_t {
    int32_t x;              /**< Column of the tile */
    int32_t z;              /**< Row of the tile */
    uint8_t texels[BOX_TERRAIN_PAINT_BYTES]; /**< RGBA, rows from -z, columns from -x */
    bool unsaved;           /**< Changed since it was loaded or saved */
} box_terrain_paint_tile_t;

struct box_terrain_paint_t {
    ecs_map_t tiles;        /**< Key of a tile to its box_terrain_paint_tile_t */
    ecs_vec_t deleted;      /**< int32_t x and z of each tile deleted since the last save */
    ecs_vec_t dirty;        /**< double[4] per rectangle the strokes changed since the last
                             *   flush */
    ecs_entity_t container; /**< Parent of the texture and the node */
    ecs_entity_t texture;   /**< Texture entity of the image */
    ecs_entity_t node;      /**< The TerrainPaintNode that reads it */
    bool repack;
    bool changed;           /**< A texel or a tile changed since the image was written */
    bool reported;          /**< The image was reported too large */
    char *folder;           /**< Folder the tiles were read from, NULL before they were */
};

/** The tiles of a TerrainPaint, on its entity, set by the engine */
typedef struct TerrainPaintTiles {
    box_terrain_paint_t *paint; /**< The tiles, NULL until the first one */
} TerrainPaintTiles;

/** The node of a texture graph that reads the image of a paint: on DomainWorld the four masks at
 * the texel, bilinear between the texels of the tiles, 0 outside them */
typedef struct TerrainPaintNode {
    ecs_entity_t texture;   /**< Texture entity of the image */
    int32_t x;              /**< Column of the first tile of the table */
    int32_t z;              /**< Row of the first tile of the table */
    int32_t columns;        /**< Tiles along x of the table */
    int32_t rows;           /**< Tiles along z of the table */
    int32_t per_row;        /**< Tiles in a row of the texels below the table */
    int32_t serial;         /**< Bumped when the pixels are written, so the graphs that read
                             *   them evaluate again */
    bool linear;            /**< Read the pixels as stored, always true */
} TerrainPaintNode;

static ECS_COMPONENT_DECLARE(TerrainPaintTiles);
static ECS_COMPONENT_DECLARE(TerrainPaintNode);

/** Get the key of a tile.
 *
 * @param x The column
 * @param z The row
 * @return The key
 */
static uint64_t box_terrain_paint_key(
    int32_t x,
    int32_t z)
{
    return ((uint64_t)(uint32_t)x << 32) | (uint64_t)(uint32_t)z;
}

/** Get the tile of a texel along an axis, rounding down.
 *
 * @param g The texel
 * @return The tile
 */
static int32_t box_terrain_paint_tile_of(
    int64_t g)
{
    const int64_t n = BOX_TERRAIN_PAINT_TEXELS;

    return (int32_t)(g >= 0 ? g / n : -((-g + n - 1) / n));
}

/** Get the tile of a paint at a column and row.
 *
 * @param paint The paint
 * @param x The column
 * @param z The row
 * @return The tile, NULL when it has none
 */
static box_terrain_paint_tile_t* box_terrain_paint_find(
    const box_terrain_paint_t *paint,
    int32_t x,
    int32_t z)
{
    return ecs_map_get_deref(&paint->tiles, box_terrain_paint_tile_t,
        box_terrain_paint_key(x, z));
}

/** Get the tile of a paint at a column and row, added with masks of 0 when it has none.
 *
 * @param paint The paint
 * @param x The column
 * @param z The row
 * @return The tile
 */
static box_terrain_paint_tile_t* box_terrain_paint_ensure(
    box_terrain_paint_t *paint,
    int32_t x,
    int32_t z)
{
    box_terrain_paint_tile_t *result = box_terrain_paint_find(paint, x, z);
    if (!result) {
        result = ecs_os_calloc_t(box_terrain_paint_tile_t);
        result->x = x;
        result->z = z;
        ecs_map_insert_ptr(&paint->tiles, box_terrain_paint_key(x, z), result);
        paint->repack = true;
        paint->changed = true;
    }

    return result;
}

/** Make a paint without tiles.
 *
 * @return The paint
 */
static box_terrain_paint_t* box_terrain_paint_new(void)
{
    box_terrain_paint_t *result = ecs_os_calloc_t(box_terrain_paint_t);
    ecs_map_init(&result->tiles, NULL);
    ecs_vec_init_t(NULL, &result->deleted, int32_t, 0);
    ecs_vec_init_t(NULL, &result->dirty, double, 0);

    return result;
}

/** Free a paint and its tiles, without deleting entities.
 *
 * @param paint The paint, NULL for none
 */
static void box_terrain_paint_free(
    box_terrain_paint_t *paint)
{
    if (!paint) {
        goto done;
    }

    ecs_map_iter_t it = ecs_map_iter(&paint->tiles);
    while (ecs_map_next(&it)) {
        ecs_os_free(ecs_map_ptr(&it));
    }

    ecs_map_fini(&paint->tiles);
    ecs_vec_fini_t(NULL, &paint->deleted, int32_t);
    ecs_vec_fini_t(NULL, &paint->dirty, double);
    ecs_os_free(paint->folder);
    ecs_os_free(paint);
done:
    return;
}

box_terrain_paint_t* box_terrain_paint_get(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const TerrainPaintTiles *c = e && ecs_is_alive(world, e) && ecs_has(world, e, TerrainPaint)
        ? ecs_get(world, e, TerrainPaintTiles) : NULL;

    return c ? c->paint : NULL;
}

/** Get the tiles of the paint of an entity, made on first use.
 *
 * @param world The world
 * @param e The entity
 * @return The tiles
 */
static box_terrain_paint_t* box_terrain_paint_of(
    ecs_world_t *world,
    ecs_entity_t e)
{
    TerrainPaintTiles *c = ecs_ensure(world, e, TerrainPaintTiles);
    if (!c->paint) {
        c->paint = box_terrain_paint_new();
        ecs_modified(world, e, TerrainPaintTiles);
    }

    return c->paint;
}

bool box_terrain_paint_bounds(
    const box_terrain_paint_t *paint,
    double out[4])
{
    bool result = false;
    out[0] = out[1] = out[2] = out[3] = 0.0;
    if (!paint) {
        goto done;
    }

    ecs_map_iter_t it = ecs_map_iter(&paint->tiles);
    while (ecs_map_next(&it)) {
        const box_terrain_paint_tile_t *t = ecs_map_ptr(&it);
        double x0 = (double)t->x * BOX_TERRAIN_PAINT_SIZE;
        double z0 = (double)t->z * BOX_TERRAIN_PAINT_SIZE;
        double x1 = x0 + BOX_TERRAIN_PAINT_SIZE, z1 = z0 + BOX_TERRAIN_PAINT_SIZE;
        out[0] = result ? fmin(out[0], x0) : x0;
        out[1] = result ? fmin(out[1], z0) : z0;
        out[2] = result ? fmax(out[2], x1) : x1;
        out[3] = result ? fmax(out[3], z1) : z1;
        result = true;
    }

done:
    return result;
}

/** Write the image of a paint: the table of its tiles and their texels.
 *
 * @param world The world
 * @param paint The paint, with its texture and node
 */
static void box_terrain_paint_write(
    ecs_world_t *world,
    box_terrain_paint_t *paint)
{
    const int32_t n = BOX_TERRAIN_PAINT_TEXELS;
    TerrainPaintNode node = *ecs_get(world, paint->node, TerrainPaintNode);
    int32_t count = ecs_map_count(&paint->tiles), slot = 0, x0 = 0, z0 = 0, x1 = -1, z1 = -1;
    int32_t width, height, j;
    ecs_map_iter_t it = ecs_map_iter(&paint->tiles);
    while (ecs_map_next(&it)) {
        const box_terrain_paint_tile_t *t = ecs_map_ptr(&it);
        x0 = slot ? (t->x < x0 ? t->x : x0) : t->x;
        z0 = slot ? (t->z < z0 ? t->z : z0) : t->z;
        x1 = slot ? (t->x > x1 ? t->x : x1) : t->x;
        z1 = slot ? (t->z > z1 ? t->z : z1) : t->z;
        slot ++;
    }

    int32_t per_row = (int32_t)ceil(sqrt((double)count));
    per_row = per_row < 1 ? 1 : per_row;
    int32_t columns = x1 - x0 + 1, rows = z1 - z0 + 1;
    width = columns > per_row * n ? columns : per_row * n;
    height = rows + ((count + per_row - 1) / per_row) * n;
    if (!count || width > BOX_TERRAIN_PAINT_IMAGE_MAX || height > BOX_TERRAIN_PAINT_IMAGE_MAX) {
        if (count && !paint->reported) {
            ecs_err("terrain paint: %d tiles over %dx%d tiles do not fit an image", count,
                columns, rows);
            paint->reported = true;
        }

        columns = rows = 0;
        width = height = 1;
    }

    TexturePixels *pixels = ecs_ensure(world, paint->texture, TexturePixels);
    int32_t changes = ecs_vec_count(&paint->dirty) / 4;
    const double *rects = ecs_vec_first(&paint->dirty);
    bool local = !paint->repack && changes && columns && pixels->pixels &&
        pixels->width == width && pixels->height == height && node.columns == columns &&
        node.rows == rows && node.per_row == per_row && node.x == x0 && node.z == z0;
    if (!local) {
        ecs_os_free(pixels->pixels);
        pixels->width = width;
        pixels->height = height;
        pixels->single_channel = false;
        pixels->pixels = ecs_os_calloc_n(uint8_t, width * height * 4);
    }

    slot = 0;
    it = ecs_map_iter(&paint->tiles);
    while (columns && ecs_map_next(&it)) {
        const box_terrain_paint_tile_t *t = ecs_map_ptr(&it);
        uint8_t *entry = &pixels->pixels[((t->z - z0) * width + (t->x - x0)) * 4];
        int32_t ax = (slot % per_row) * n, az = rows + (slot / per_row) * n;
        slot ++;
        if (local) {
            double x = (double)t->x * BOX_TERRAIN_PAINT_SIZE;
            double z = (double)t->z * BOX_TERRAIN_PAINT_SIZE;
            bool hit = false;
            for (int32_t i = 0; i < changes && !hit; i ++) {
                const double *r = rects + i * 4;
                hit = r[0] <= x + BOX_TERRAIN_PAINT_SIZE && r[2] >= x &&
                    r[1] <= z + BOX_TERRAIN_PAINT_SIZE && r[3] >= z;
            }

            if (!hit) {
                continue;
            }
        }

        entry[0] = (uint8_t)(slot >> 8);
        entry[1] = (uint8_t)(slot & 255);
        entry[3] = 255;
        for (j = 0; j < n; j ++) {
            ecs_os_memcpy(&pixels->pixels[((az + j) * width + ax) * 4], &t->texels[j * n * 4],
                n * 4);
        }
    }

    box_textures_t *textures = local ? box_textures_get(world) : NULL;
    if (textures) {
        textures->changed_rects = rects;
        textures->changed_count = changes;
        textures->changed_node = paint->texture;
    }

    ecs_modified(world, paint->texture, TexturePixels);
    if (textures) {
        textures->changed_node = paint->node;
    }

    node.x = x0;
    node.z = z0;
    node.columns = columns;
    node.rows = rows;
    node.per_row = per_row;
    node.serial ++;
    ecs_set_ptr(world, paint->node, TerrainPaintNode, &node);
    if (textures) {
        textures->changed_node = 0;
        textures->changed_count = 0;
        textures->changed_rects = NULL;
    }

    paint->repack = false;
    paint->changed = false;
}

ecs_entity_t box_terrain_paint_flush(
    ecs_world_t *world,
    box_terrain_paint_t *paint,
    ecs_entity_t scene,
    ecs_vec_t *dirty)
{
    int32_t count = ecs_vec_count(&paint->dirty);
    if (!paint->container || !ecs_is_alive(world, paint->container)) {
        paint->container = scene ? ecs_new_w_pair(world, EcsChildOf, scene) : ecs_new(world);
        paint->texture = paint->node = 0;
    }

    if (!paint->texture || !ecs_is_alive(world, paint->texture) || !paint->node ||
        !ecs_is_alive(world, paint->node))
    {
        paint->texture = ecs_new_w_pair(world, EcsChildOf, paint->container);
        paint->node = ecs_new_w_pair(world, EcsChildOf, paint->container);
        ecs_set(world, paint->node, TerrainPaintNode, {
            .texture = paint->texture, .linear = true });
        paint->changed = true;
    }

    if (paint->changed) {
        box_terrain_paint_write(world, paint);
    }

    if (dirty && count) {
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, dirty, double, count),
            ecs_vec_first(&paint->dirty), double, count);
    }

    ecs_vec_clear(&paint->dirty);

    return paint->node;
}

/** Read a mask of a paint at a texel.
 *
 * @param paint The paint
 * @param gx Column of the texel
 * @param gz Row of the texel
 * @param channel The mask
 * @return The mask, 0 outside the tiles
 */
static float box_terrain_paint_texel(
    const box_terrain_paint_t *paint,
    int64_t gx,
    int64_t gz,
    int32_t channel)
{
    const int32_t n = BOX_TERRAIN_PAINT_TEXELS;
    int32_t tx = box_terrain_paint_tile_of(gx), tz = box_terrain_paint_tile_of(gz);
    const box_terrain_paint_tile_t *t = box_terrain_paint_find(paint, tx, tz);
    int64_t i = (gz - (int64_t)tz * n) * n + (gx - (int64_t)tx * n);

    return t ? (float)t->texels[i * 4 + channel] / 255.0f : 0.0f;
}

float box_terrain_paint_mask(
    const ecs_world_t *world,
    ecs_entity_t e,
    int32_t channel,
    double x,
    double z)
{
    const box_terrain_paint_t *paint = box_terrain_paint_get(world, e);
    float result = 0.0f;
    if (!paint || channel < 0 || channel > 3 || !isfinite(x) || !isfinite(z)) {
        goto done;
    }

    double sx = x / BOX_TERRAIN_PAINT_SPACING, sz = z / BOX_TERRAIN_PAINT_SPACING;
    double fx = floor(sx), fz = floor(sz);
    float ax = (float)(sx - fx), az = (float)(sz - fz);
    int64_t gx = (int64_t)fx, gz = (int64_t)fz;
    float top = glm_lerp(box_terrain_paint_texel(paint, gx, gz, channel),
        box_terrain_paint_texel(paint, gx + 1, gz, channel), ax);
    float bottom = glm_lerp(box_terrain_paint_texel(paint, gx, gz + 1, channel),
        box_terrain_paint_texel(paint, gx + 1, gz + 1, channel), ax);
    result = glm_lerp(top, bottom, az);
done:
    return result;
}

/** Delete the tiles of a paint whose masks are all 0 among those a rectangle of texels touches.
 *
 * @param paint The paint
 * @param x0 First tile column
 * @param z0 First tile row
 * @param x1 Last tile column
 * @param z1 Last tile row
 */
static void box_terrain_paint_prune(
    box_terrain_paint_t *paint,
    int32_t x0,
    int32_t z0,
    int32_t x1,
    int32_t z1)
{
    int32_t x, z, i;
    for (z = z0; z <= z1; z ++) {
        for (x = x0; x <= x1; x ++) {
            box_terrain_paint_tile_t *t = box_terrain_paint_find(paint, x, z);
            bool empty = t != NULL;
            for (i = 0; t && empty && i < BOX_TERRAIN_PAINT_BYTES; i ++) {
                empty = !t->texels[i];
            }

            if (empty) {
                int32_t *deleted = ecs_vec_grow_t(NULL, &paint->deleted, int32_t, 2);
                deleted[0] = x;
                deleted[1] = z;
                ecs_map_remove(&paint->tiles, box_terrain_paint_key(x, z));
                ecs_os_free(t);
                paint->repack = true;
                paint->changed = true;
            }
        }
    }
}

bool box_terrain_paint_stroke(
    ecs_world_t *world,
    ecs_entity_t e,
    int32_t channel,
    double x,
    double z,
    double radius,
    float amount)
{
    const int32_t n = BOX_TERRAIN_PAINT_TEXELS;
    const double sp = BOX_TERRAIN_PAINT_SPACING;
    box_terrain_paint_t *paint = NULL;
    int64_t gx, gz;
    bool result = false;
    if (!e || !ecs_is_alive(world, e) || !ecs_has(world, e, TerrainPaint) || channel < 0 ||
        channel > 3 || !(radius > 0.0) || radius > 4096.0 || !isfinite(x) || !isfinite(z) ||
        !isfinite(amount) || amount == 0.0f)
    {
        goto done;
    }

    paint = box_terrain_paint_of(world, e);
    int64_t x0 = (int64_t)ceil((x - radius) / sp), x1 = (int64_t)floor((x + radius) / sp);
    int64_t z0 = (int64_t)ceil((z - radius) / sp), z1 = (int64_t)floor((z + radius) / sp);
    for (gz = z0; gz <= z1; gz ++) {
        for (gx = x0; gx <= x1; gx ++) {
            double d = hypot((double)gx * sp - x, (double)gz * sp - z) / radius;
            double w = d < 1.0 ? (1.0 - d * d) * (1.0 - d * d) : 0.0;
            int32_t tx = box_terrain_paint_tile_of(gx), tz = box_terrain_paint_tile_of(gz);
            box_terrain_paint_tile_t *t = box_terrain_paint_find(paint, tx, tz);
            if (w <= 0.0 || (!t && amount < 0.0f)) {
                continue;
            }

            t = t ? t : box_terrain_paint_ensure(paint, tx, tz);
            uint8_t *texel = &t->texels[((gz - (int64_t)tz * n) * n +
                (gx - (int64_t)tx * n)) * 4 + channel];
            double v = round(((double)*texel / 255.0 + (double)amount * w) * 255.0);
            uint8_t q = (uint8_t)glm_clamp(v, 0.0, 255.0);
            if (q != *texel) {
                *texel = q;
                t->unsaved = true;
                paint->changed = true;
                result = true;
            }
        }
    }

    if (amount < 0.0f) {
        box_terrain_paint_prune(paint, box_terrain_paint_tile_of(x0),
            box_terrain_paint_tile_of(z0), box_terrain_paint_tile_of(x1),
            box_terrain_paint_tile_of(z1));
    }

    if (result) {
        double *r = ecs_vec_grow_t(NULL, &paint->dirty, double, 4);
        r[0] = x - radius - sp;
        r[1] = z - radius - sp;
        r[2] = x + radius + sp;
        r[3] = z + radius + sp;
        box_terrain_watch_touch(world);
    }

done:
    return result;
}

/** Get the folder of the files of a paint, located from the working directory.
 *
 * @param world The world
 * @param e The entity of the paint
 * @return The folder, owned by the caller, NULL without one
 */
static char* box_terrain_paint_folder(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const TerrainPaint *v = ecs_get(world, e, TerrainPaint);

    return v && v->path && v->path[0] ? box_app_locate(v->path) : NULL;
}

/** Read the tiles of a paint from the PNG files of its folder, x_z.png each, unless they were
 * read from that folder before, so setting the TerrainPaint again keeps the strokes since.
 *
 * @param world The world or a stage
 * @param e The entity of the paint
 * @return Tiles read
 */
static int32_t box_terrain_paint_load(
    ecs_world_t *world,
    ecs_entity_t e)
{
    const int32_t n = BOX_TERRAIN_PAINT_TEXELS;
    char *folder = box_terrain_paint_folder(world, e);
    ecs_vec_t entries;
    int32_t i, result = 0;
    box_terrain_paint_t *paint = NULL;
    ecs_vec_init_t(NULL, &entries, box_file_entry_t, 0);
    if (!folder) {
        goto done;
    }

    paint = box_terrain_paint_of(world, e);
    if (paint->folder && !strcmp(paint->folder, folder)) {
        goto done;
    }

    ecs_os_free(paint->folder);
    paint->folder = ecs_os_strdup(folder);
    if (!box_file_list(folder, &entries)) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&entries); i ++) {
        const box_file_entry_t *entry = ecs_vec_get_t(&entries, box_file_entry_t, i);
        int32_t x, z, w = 0, h = 0;
        char tail[8] = {0};
        if (entry->dir || sscanf(entry->name, "%d_%d.%4s", &x, &z, tail) != 3 ||
            strcmp(tail, "png"))
        {
            continue;
        }

        char *path = flecs_asprintf("%s/%s", folder, entry->name);
        int64_t size = 0;
        uint8_t *data = box_file_read(path, 0, &size);
        uint8_t *pixels = data
            ? box_texture_decode_memory(data, (int32_t)size, 4, false, &w, &h) : NULL;
        if (pixels && w == n && h == n) {
            box_terrain_paint_tile_t *t = box_terrain_paint_ensure(paint, x, z);
            ecs_os_memcpy(t->texels, pixels, BOX_TERRAIN_PAINT_BYTES);
            t->unsaved = false;
            paint->changed = true;
            double *r = ecs_vec_grow_t(NULL, &paint->dirty, double, 4);
            r[0] = (double)x * BOX_TERRAIN_PAINT_SIZE;
            r[1] = (double)z * BOX_TERRAIN_PAINT_SIZE;
            r[2] = r[0] + BOX_TERRAIN_PAINT_SIZE;
            r[3] = r[1] + BOX_TERRAIN_PAINT_SIZE;
            result ++;
        } else {
            ecs_warn("terrain paint: cannot read %s as a %dx%d image", path, n, n);
        }

        ecs_os_free(pixels);
        ecs_os_free(data);
        ecs_os_free(path);
    }

done:
    box_file_list_free(&entries);
    ecs_os_free(folder);

    return result;
}

bool box_terrain_paint_save(
    ecs_world_t *world,
    ecs_entity_t e)
{
    const int32_t n = BOX_TERRAIN_PAINT_TEXELS;
    char *folder = e && ecs_is_alive(world, e) ? box_terrain_paint_folder(world, e) : NULL;
    box_terrain_paint_t *paint = box_terrain_paint_get(world, e);
    int32_t i;
    bool result = folder != NULL;
    if (!folder || !paint) {
        goto done;
    }

    mkdir(folder, 0755);
    const int32_t *deleted = ecs_vec_first(&paint->deleted);
    for (i = 0; i < ecs_vec_count(&paint->deleted) / 2; i ++) {
        if (!box_terrain_paint_find(paint, deleted[i * 2], deleted[i * 2 + 1])) {
            char *path = flecs_asprintf("%s/%d_%d.png", folder, deleted[i * 2],
                deleted[i * 2 + 1]);
            unlink(path);
            ecs_os_free(path);
        }
    }

    ecs_vec_clear(&paint->deleted);
    ecs_map_iter_t it = ecs_map_iter(&paint->tiles);
    while (ecs_map_next(&it)) {
        box_terrain_paint_tile_t *t = ecs_map_ptr(&it);
        if (!t->unsaved) {
            continue;
        }

        char *path = flecs_asprintf("%s/%d_%d.png", folder, t->x, t->z);
        bool written = stbi_write_png(path, n, n, 4, t->texels, n * 4) != 0;
        if (!written) {
            ecs_err("terrain paint: cannot write %s", path);
        }

        t->unsaved = !written;
        result = result && written;
        ecs_os_free(path);
    }

done:
    ecs_os_free(folder);

    return result;
}

/** Read the files of every set TerrainPaint into its tiles.
 *
 * @param it The iterator of the observer
 */
static void BoxTerrainOnPaintSet(
    ecs_iter_t *it)
{
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        box_terrain_paint_load(it->stage, it->entities[i]);
    }
}

/** Free the tiles of TerrainPaintTiles values.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti The type info
 */
static void box_terrain_paint_tiles_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TerrainPaintTiles *values = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_terrain_paint_free(values[i].paint);
        values[i].paint = NULL;
    }
}

/** Move TerrainPaintTiles values with their tiles.
 *
 * @param dst The values moved to
 * @param src The values moved from, left without tiles
 * @param count Number of values
 * @param ti The type info
 */
static void box_terrain_paint_tiles_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TerrainPaintTiles *to = dst, *from = src;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_terrain_paint_free(to[i].paint);
        to[i].paint = from[i].paint;
        from[i].paint = NULL;
    }
}

/** Copy TerrainPaintTiles: a copy starts without tiles.
 *
 * @param dst The values copied to
 * @param src The values copied from
 * @param count Number of values
 * @param ti The type info
 */
static void box_terrain_paint_tiles_copy(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)dst;
    (void)src;
    (void)count;
    (void)ti;
}

/** Delete the image of the paint of an entity that loses its TerrainPaintTiles.
 *
 * @param it The iterator of the observer
 */
static void BoxTerrainOnPaintRemove(
    ecs_iter_t *it)
{
    const TerrainPaintTiles *values = ecs_field(it, TerrainPaintTiles, 0);
    int32_t i;
    if (ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        box_terrain_paint_t *paint = values[i].paint;
        if (paint && paint->container && ecs_is_alive(it->world, paint->container)) {
            ecs_delete(it->stage, paint->container);
        }
    }

done:
    return;
}

/** Write the window element of a paint node: the origin of the window in texels from the first
 * texel of the first tile of its table, computed in double precision.
 *
 * @param node The TerrainPaintNode
 * @param origin X and z of the origin of the window
 * @param out Receives one vec4
 */
static void box_terrain_paint_node_window(
    const void *node,
    const double origin[2],
    uint32_t *out)
{
    const TerrainPaintNode *n = node;
    float o[2] = {
        (float)(origin[0] / BOX_TERRAIN_PAINT_SPACING - (double)n->x * BOX_TERRAIN_PAINT_TEXELS),
        (float)(origin[1] / BOX_TERRAIN_PAINT_SPACING - (double)n->z * BOX_TERRAIN_PAINT_TEXELS)
    };
    ecs_os_memcpy(out, o, ECS_SIZEOF(o));
}

void box_terrain_paint_node_kind(
    ecs_world_t *world)
{
    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TerrainPaintNode),
        .output = TexVector,
        .params = {
            { "columns", offsetof(TerrainPaintNode, columns), 4, BOX_TEXTURE_PARAM_I32 },
            { "rows", offsetof(TerrainPaintNode, rows), 4, BOX_TEXTURE_PARAM_I32 },
            { "per_row", offsetof(TerrainPaintNode, per_row), 4, BOX_TEXTURE_PARAM_I32 },
            { "serial", offsetof(TerrainPaintNode, serial), 4, BOX_TEXTURE_PARAM_I32 }
        },
        .function = "box_terrain_paint",
        .file = "etc/shaders/texture_nodes/terrain_paint.wgsl",
        .texture = "texture",
        .texture_offset = offsetof(TerrainPaintNode, texture),
        .linear = "linear",
        .linear_offset = offsetof(TerrainPaintNode, linear),
        .window = box_terrain_paint_node_window,
        .window_size = 1
    });
}

/** Script function paint_stroke(entity, channel, x, z, radius, amount): add amount to a mask of
 * the paint of the entity around x, z, true when a texel changed.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives whether a texel changed
 */
static void box_terrain_fn_paint_stroke(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    *(bool*)result->ptr = box_terrain_paint_stroke(ctx->world,
        *(const ecs_entity_t*)argv[0].ptr, *(const int32_t*)argv[1].ptr,
        *(const double*)argv[2].ptr, *(const double*)argv[3].ptr,
        *(const double*)argv[4].ptr, (float)*(const double*)argv[5].ptr);
}

/** Script function paint_mask(entity, channel, x, z): a mask of the paint of the entity at x, z.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the mask
 */
static void box_terrain_fn_paint_mask(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    *(float*)result->ptr = box_terrain_paint_mask(ctx->world,
        *(const ecs_entity_t*)argv[0].ptr, *(const int32_t*)argv[1].ptr,
        *(const double*)argv[2].ptr, *(const double*)argv[3].ptr);
}

/** Script function paint_save(entity): write the changed tiles of the paint of the entity to its
 * folder, true when every file was written.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives whether every file was written
 */
static void box_terrain_fn_paint_save(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    *(bool*)result->ptr = box_terrain_paint_save(ctx->world,
        *(const ecs_entity_t*)argv[0].ptr);
}

void box_terrain_paint_import(
    ecs_world_t *world)
{
    ecs_entity_t module = ecs_get_scope(world);
    box_owned_hooks(world, TerrainPaint, BOX_OWNED_STR(TerrainPaint, path));
    ECS_COMPONENT_DEFINE(world, TerrainPaintNode);
    ECS_COMPONENT_DEFINE(world, TerrainPaintTiles);
    ecs_set_hooks(world, TerrainPaintTiles, {
        .ctor = flecs_default_ctor,
        .dtor = box_terrain_paint_tiles_dtor,
        .move = box_terrain_paint_tiles_move,
        .copy = box_terrain_paint_tiles_copy
    });
    ecs_add_pair(world, ecs_id(TerrainPaintTiles), EcsOnInstantiate, EcsDontInherit);

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnPaintSet" }),
        .query.terms = {{ .id = ecs_id(TerrainPaint) }},
        .events = { EcsOnSet },
        .callback = BoxTerrainOnPaintSet
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnPaintRemove" }),
        .query.terms = {{ .id = ecs_id(TerrainPaintTiles) }},
        .events = { EcsOnRemove },
        .callback = BoxTerrainOnPaintRemove
    });

    ecs_function(world, {
        .name = "paint_stroke",
        .parent = module,
        .return_type = ecs_id(ecs_bool_t),
        .params = {
            { "entity", ecs_id(ecs_entity_t) },
            { "channel", ecs_id(ecs_i32_t) },
            { "x", ecs_id(ecs_f64_t) },
            { "z", ecs_id(ecs_f64_t) },
            { "radius", ecs_id(ecs_f64_t) },
            { "amount", ecs_id(ecs_f64_t) }
        },
        .callback = box_terrain_fn_paint_stroke
    });

    ecs_function(world, {
        .name = "paint_mask",
        .parent = module,
        .return_type = ecs_id(ecs_f32_t),
        .params = {
            { "entity", ecs_id(ecs_entity_t) },
            { "channel", ecs_id(ecs_i32_t) },
            { "x", ecs_id(ecs_f64_t) },
            { "z", ecs_id(ecs_f64_t) }
        },
        .callback = box_terrain_fn_paint_mask
    });

    ecs_function(world, {
        .name = "paint_save",
        .parent = module,
        .return_type = ecs_id(ecs_bool_t),
        .params = {{ "entity", ecs_id(ecs_entity_t) }},
        .callback = box_terrain_fn_paint_save
    });
}
