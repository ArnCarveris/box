/**
 * @file terrain/sculpt.c
 * @brief The height deltas of a TerrainSculpt: sparse tiles of BOX_TERRAIN_SCULPT_SIZE meters
 * that the brushes write, the images of them each level of the heights reads, and their files,
 * one PNG per tile in the folder of the sculpt.
 */

#include "modifier.h"
#include "../app/watch.h"
#include "../posix.h"
#include <math.h>
#include <stb_image_write.h>
#include <sys/stat.h>

ECS_COMPONENT_DECLARE(TerrainSculptTiles);

/** Get the key of a tile or an image.
 *
 * @param x The column
 * @param z The row
 * @return The key
 */
static uint64_t box_terrain_sculpt_key(
    int32_t x,
    int32_t z)
{
    return ((uint64_t)(uint32_t)x << 32) | (uint64_t)(uint32_t)z;
}

/** Get the tile of a sculpt at a column and row.
 *
 * @param sculpt The sculpt
 * @param x The column
 * @param z The row
 * @return The tile, NULL when it has none
 */
static box_terrain_sculpt_tile_t* box_terrain_sculpt_find(
    const box_terrain_sculpt_t *sculpt,
    int32_t x,
    int32_t z)
{
    return ecs_map_get_deref(&sculpt->tiles, box_terrain_sculpt_tile_t,
        box_terrain_sculpt_key(x, z));
}

/** Get the tile of a sculpt at a column and row, added with deltas of 0 when it has none, with
 * the images of each level over it.
 *
 * @param sculpt The sculpt
 * @param x The column
 * @param z The row
 * @return The tile
 */
static box_terrain_sculpt_tile_t* box_terrain_sculpt_ensure(
    box_terrain_sculpt_t *sculpt,
    int32_t x,
    int32_t z)
{
    box_terrain_sculpt_tile_t *result = box_terrain_sculpt_find(sculpt, x, z);
    int32_t k;
    if (result) {
        goto done;
    }

    result = ecs_os_calloc_t(box_terrain_sculpt_tile_t);
    result->x = x;
    result->z = z;
    ecs_map_insert_ptr(&sculpt->tiles, box_terrain_sculpt_key(x, z), result);
    for (k = 0; k < BOX_TERRAIN_SCULPT_LEVELS; k ++) {
        uint64_t key = box_terrain_sculpt_key(x >> k, z >> k);
        box_terrain_sculpt_image_t *image = ecs_map_get_deref(&sculpt->images[k],
            box_terrain_sculpt_image_t, key);
        if (!image) {
            image = ecs_os_calloc_t(box_terrain_sculpt_image_t);
            ecs_map_insert_ptr(&sculpt->images[k], key, image);
        }

        image->dirty = true;
    }

    int32_t *added = ecs_vec_grow_t(NULL, &sculpt->added, int32_t, 2);
    added[0] = x;
    added[1] = z;
    sculpt->serial ++;
    sculpt->dirty = true;
done:
    return result;
}

/** Make a sculpt without tiles.
 *
 * @return The sculpt
 */
static box_terrain_sculpt_t* box_terrain_sculpt_new(void)
{
    box_terrain_sculpt_t *result = ecs_os_calloc_t(box_terrain_sculpt_t);
    int32_t k;
    ecs_map_init(&result->tiles, NULL);
    ecs_vec_init_t(NULL, &result->added, int32_t, 0);
    for (k = 0; k < BOX_TERRAIN_SCULPT_LEVELS; k ++) {
        ecs_map_init(&result->images[k], NULL);
    }

    return result;
}

/** Free a sculpt, its tiles and its images, without deleting entities.
 *
 * @param sculpt The sculpt, NULL for none
 */
static void box_terrain_sculpt_free(
    box_terrain_sculpt_t *sculpt)
{
    int32_t k;
    if (!sculpt) {
        goto done;
    }

    ecs_map_iter_t it = ecs_map_iter(&sculpt->tiles);
    while (ecs_map_next(&it)) {
        ecs_os_free(ecs_map_ptr(&it));
    }

    ecs_map_fini(&sculpt->tiles);
    for (k = 0; k < BOX_TERRAIN_SCULPT_LEVELS; k ++) {
        it = ecs_map_iter(&sculpt->images[k]);
        while (ecs_map_next(&it)) {
            ecs_os_free(ecs_map_ptr(&it));
        }

        ecs_map_fini(&sculpt->images[k]);
    }

    ecs_vec_fini_t(NULL, &sculpt->added, int32_t);
    ecs_os_free(sculpt->folder);
    ecs_os_free(sculpt);
done:
    return;
}

box_terrain_sculpt_t* box_terrain_sculpt_get(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const TerrainSculptTiles *c = e && ecs_is_alive(world, e)
        ? ecs_get(world, e, TerrainSculptTiles) : NULL;

    return c ? c->sculpt : NULL;
}

/** Get the tiles of the sculpt of an entity, made on first use.
 *
 * @param world The world
 * @param e The entity
 * @return The tiles
 */
static box_terrain_sculpt_t* box_terrain_sculpt_of(
    ecs_world_t *world,
    ecs_entity_t e)
{
    TerrainSculptTiles *c = ecs_ensure(world, e, TerrainSculptTiles);
    if (!c->sculpt) {
        c->sculpt = box_terrain_sculpt_new();
        ecs_modified(world, e, TerrainSculptTiles);
    }

    return c->sculpt;
}

int32_t box_terrain_sculpt_level(
    double spacing)
{
    double ratio = spacing / BOX_TERRAIN_SCULPT_SPACING;
    int32_t result = ratio > 1.0 ? (int32_t)floor(log2(ratio) + 1e-6) : 0;

    return result < BOX_TERRAIN_SCULPT_LEVELS ? result : BOX_TERRAIN_SCULPT_LEVELS - 1;
}

/** Encode a delta in the 16 bits of an image: red the high byte, green the low byte.
 *
 * @param delta Meters
 * @param out Receives the red, green, blue and alpha
 */
static void box_terrain_sculpt_encode(
    float delta,
    uint8_t *out)
{
    double v = round((double)delta / BOX_TERRAIN_SCULPT_RANGE * 32768.0) + 32768.0;
    int32_t q = (int32_t)glm_clamp(v, 0.0, 65535.0);
    out[0] = (uint8_t)(q >> 8);
    out[1] = (uint8_t)(q & 255);
    out[2] = 0;
    out[3] = 255;
}

/** Decode a delta from the 16 bits of an image.
 *
 * @param in The red and green
 * @return Meters
 */
static float box_terrain_sculpt_decode(
    const uint8_t *in)
{
    int32_t q = (int32_t)in[0] * 256 + (int32_t)in[1];

    return (float)(((double)q - 32768.0) / 32768.0 * BOX_TERRAIN_SCULPT_RANGE);
}

/** Write the pixels of an image of a sculpt: every 2^level-th delta of the tiles under it.
 *
 * @param world The world
 * @param sculpt The sculpt
 * @param image The image, with its texture and node
 * @param level Its level
 * @param ix Its column in the grid of its level
 * @param iz Its row
 */
static void box_terrain_sculpt_write(
    ecs_world_t *world,
    const box_terrain_sculpt_t *sculpt,
    box_terrain_sculpt_image_t *image,
    int32_t level,
    int32_t ix,
    int32_t iz)
{
    const int32_t n = BOX_TERRAIN_SCULPT_TEXELS;
    TexturePixels *pixels = ecs_ensure(world, image->texture, TexturePixels);
    int32_t i, j;
    ecs_os_free(pixels->pixels);
    pixels->width = n;
    pixels->height = n;
    pixels->single_channel = false;
    pixels->pixels = ecs_os_malloc_n(uint8_t, n * n * 4);
    for (j = 0; j < n; j ++) {
        for (i = 0; i < n; i ++) {
            int64_t gx = ((int64_t)ix * n + i) << level, gz = ((int64_t)iz * n + j) << level;
            int32_t tx = (int32_t)(gx >= 0 ? gx / n : -((-gx + n - 1) / n));
            int32_t tz = (int32_t)(gz >= 0 ? gz / n : -((-gz + n - 1) / n));
            const box_terrain_sculpt_tile_t *t = box_terrain_sculpt_find(sculpt, tx, tz);
            float d = t ? t->deltas[(gz - (int64_t)tz * n) * n + (gx - (int64_t)tx * n)] : 0.0f;
            box_terrain_sculpt_encode(d, &pixels->pixels[(j * n + i) * 4]);
        }
    }

    ecs_modified(world, image->texture, TexturePixels);
    if (image->node && ecs_is_alive(world, image->node)) {
        TerrainSculptNode *node = ecs_get_mut(world, image->node, TerrainSculptNode);
        node->serial ++;
        ecs_modified(world, image->node, TerrainSculptNode);
    }

    image->dirty = false;
}

int32_t box_terrain_sculpt_nodes(
    ecs_world_t *world,
    box_terrain_sculpt_t *sculpt,
    int32_t level,
    const double rect[4],
    ecs_entity_t *out,
    uint64_t *keys)
{
    double size = BOX_TERRAIN_SCULPT_SIZE * ldexp(1.0, level);
    double spacing = BOX_TERRAIN_SCULPT_SPACING * ldexp(1.0, level);
    int32_t x0 = (int32_t)floor(rect[0] / size), x1 = (int32_t)floor(rect[2] / size);
    int32_t z0 = (int32_t)floor(rect[1] / size), z1 = (int32_t)floor(rect[3] / size);
    int32_t x, z, result = 0;
    for (z = z0; z <= z1; z ++) {
        for (x = x0; x <= x1 && result < BOX_TERRAIN_SCULPT_NODES; x ++) {
            uint64_t key = box_terrain_sculpt_key(x, z);
            box_terrain_sculpt_image_t *image = ecs_map_get_deref(&sculpt->images[level],
                box_terrain_sculpt_image_t, key);
            if (!image) {
                continue;
            }

            if (!sculpt->container || !ecs_is_alive(world, sculpt->container)) {
                sculpt->container = ecs_new(world);
            }

            if (!image->texture || !ecs_is_alive(world, image->texture)) {
                image->texture = ecs_new_w_pair(world, EcsChildOf, sculpt->container);
                image->node = ecs_new_w_pair(world, EcsChildOf, sculpt->container);
                ecs_set(world, image->node, TerrainSculptNode, {
                    .texture = image->texture, .spacing = (float)spacing,
                    .range = BOX_TERRAIN_SCULPT_RANGE, .x = x, .z = z, .linear = true });
                box_terrain_sculpt_write(world, sculpt, image, level, x, z);
            }

            keys[result] = key ^ ((uint64_t)level << 58);
            out[result ++] = image->node;
        }
    }

    return result;
}

bool box_terrain_sculpt_bounds(
    const box_terrain_sculpt_t *sculpt,
    double out[4])
{
    bool result = false;
    out[0] = out[1] = out[2] = out[3] = 0.0;
    if (!sculpt) {
        goto done;
    }

    ecs_map_iter_t it = ecs_map_iter(&sculpt->tiles);
    while (ecs_map_next(&it)) {
        const box_terrain_sculpt_tile_t *t = ecs_map_ptr(&it);
        double x0 = (double)t->x * BOX_TERRAIN_SCULPT_SIZE;
        double z0 = (double)t->z * BOX_TERRAIN_SCULPT_SIZE;
        double x1 = x0 + BOX_TERRAIN_SCULPT_SIZE, z1 = z0 + BOX_TERRAIN_SCULPT_SIZE;
        out[0] = result ? fmin(out[0], x0) : x0;
        out[1] = result ? fmin(out[1], z0) : z0;
        out[2] = result ? fmax(out[2], x1) : x1;
        out[3] = result ? fmax(out[3], z1) : z1;
        result = true;
    }

done:
    return result;
}

void box_terrain_sculpt_flush(
    ecs_world_t *world,
    box_terrain_sculpt_t *sculpt,
    ecs_entity_t scene,
    ecs_vec_t *dirty)
{
    const int32_t *added = ecs_vec_first(&sculpt->added);
    int32_t i, k, n = ecs_vec_count(&sculpt->added) / 2;
    double reach = BOX_TERRAIN_SCULPT_SPACING * ldexp(1.0, BOX_TERRAIN_SCULPT_LEVELS - 1);
    if (scene && sculpt->container && ecs_is_alive(world, sculpt->container) &&
        ecs_get_parent(world, sculpt->container) != scene)
    {
        ecs_add_pair(world, sculpt->container, EcsChildOf, scene);
    }

    for (i = 0; i < n; i ++) {
        double *r = ecs_vec_grow_t(NULL, dirty, double, 4);
        r[0] = (double)added[i * 2] * BOX_TERRAIN_SCULPT_SIZE - reach;
        r[1] = (double)added[i * 2 + 1] * BOX_TERRAIN_SCULPT_SIZE - reach;
        r[2] = (double)(added[i * 2] + 1) * BOX_TERRAIN_SCULPT_SIZE + reach;
        r[3] = (double)(added[i * 2 + 1] + 1) * BOX_TERRAIN_SCULPT_SIZE + reach;
    }

    ecs_vec_clear(&sculpt->added);
    if (!sculpt->dirty) {
        goto done;
    }

    ecs_map_iter_t it = ecs_map_iter(&sculpt->tiles);
    while (ecs_map_next(&it)) {
        box_terrain_sculpt_tile_t *t = ecs_map_ptr(&it);
        for (k = 0; t->dirty && k < BOX_TERRAIN_SCULPT_LEVELS; k ++) {
            box_terrain_sculpt_image_t *image = ecs_map_get_deref(&sculpt->images[k],
                box_terrain_sculpt_image_t, box_terrain_sculpt_key(t->x >> k, t->z >> k));
            image->dirty = true;
        }

        t->dirty = false;
    }

    for (k = 0; k < BOX_TERRAIN_SCULPT_LEVELS; k ++) {
        it = ecs_map_iter(&sculpt->images[k]);
        while (ecs_map_next(&it)) {
            box_terrain_sculpt_image_t *image = ecs_map_ptr(&it);
            uint64_t key = ecs_map_key(&it);
            if (image->dirty && image->texture && ecs_is_alive(world, image->texture)) {
                box_terrain_sculpt_write(world, sculpt, image, k, (int32_t)(key >> 32),
                    (int32_t)(uint32_t)key);
            }
        }
    }

    sculpt->dirty = false;
done:
    return;
}

/** Find the terrain a modifier belongs to: its nearest ancestor with a Terrain.
 *
 * @param world The world
 * @param e The modifier
 * @return The terrain, 0 for none
 */
static ecs_entity_t box_terrain_sculpt_terrain(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t cur = e ? ecs_get_parent(world, e) : 0;
    while (cur && !ecs_has(world, cur, Terrain)) {
        cur = ecs_get_parent(world, cur);
    }

    return cur;
}

/** What a stroke of a brush does at a delta */
typedef enum box_terrain_brush_t {
    BOX_TERRAIN_BRUSH_RAISE,    /**< Adds the amount */
    BOX_TERRAIN_BRUSH_FLATTEN,  /**< Moves the ground toward a height */
    BOX_TERRAIN_BRUSH_SMOOTH    /**< Moves the ground toward the mean around it */
} box_terrain_brush_t;

/** A stroke of a brush */
typedef struct box_terrain_stroke_t {
    box_terrain_brush_t brush;  /**< What it does */
    double x;                   /**< X of its middle in the frame of the terrain */
    double z;                   /**< Z of its middle */
    double radius;              /**< Meters it reaches */
    double value;               /**< Meters added, or the height a flatten moves toward */
    double strength;            /**< Part of the way a flatten or smooth moves, 0 to 1 */
} box_terrain_stroke_t;

/** Get the change of the ground a stroke makes at a point before its falloff, from the heights
 * of the terrain there.
 *
 * @param world The world
 * @param terrain The terrain, 0 without one
 * @param s The stroke
 * @param x X of the point in the frame of the terrain
 * @param z Z of the point
 * @param out Receives the change
 * @return Whether the heights it reads are resident
 */
static bool box_terrain_stroke_change(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    const box_terrain_stroke_t *s,
    double x,
    double z,
    double *out)
{
    float h = 0.0f, n[4] = {0};
    double step = fmax(0.25 * s->radius, BOX_TERRAIN_SCULPT_SPACING);
    bool result = true;
    *out = s->value;
    if (s->brush == BOX_TERRAIN_BRUSH_RAISE) {
        goto done;
    }

    result = terrain && box_terrain_height(world, terrain, x, z, &h);
    if (result && s->brush == BOX_TERRAIN_BRUSH_FLATTEN) {
        *out = (s->value - (double)h) * s->strength;
    } else if (result) {
        result = box_terrain_height(world, terrain, x - step, z, &n[0]) &&
            box_terrain_height(world, terrain, x + step, z, &n[1]) &&
            box_terrain_height(world, terrain, x, z - step, &n[2]) &&
            box_terrain_height(world, terrain, x, z + step, &n[3]);
        double mean = ((double)h + n[0] + n[1] + n[2] + n[3]) / 5.0;
        *out = (mean - (double)h) * s->strength;
    }

done:
    return result;
}

/** Apply a stroke of a brush to the deltas of a sculpt within its radius, by a falloff of
 * (1 - (d / r)^2)^2, adding the tiles it reaches.
 *
 * @param world The world
 * @param e The entity of the sculpt
 * @param s The stroke
 * @return Whether it changed a delta
 */
static bool box_terrain_stroke(
    ecs_world_t *world,
    ecs_entity_t e,
    const box_terrain_stroke_t *s)
{
    const int32_t n = BOX_TERRAIN_SCULPT_TEXELS;
    const double sp = BOX_TERRAIN_SCULPT_SPACING;
    ecs_entity_t terrain = box_terrain_sculpt_terrain(world, e);
    box_terrain_sculpt_t *sculpt = NULL;
    int64_t gx, gz;
    bool result = false;
    if (!e || !ecs_is_alive(world, e) || !(s->radius > 0.0) || !isfinite(s->x) ||
        !isfinite(s->z) || !isfinite(s->value) || s->radius > 4096.0)
    {
        goto done;
    }

    sculpt = box_terrain_sculpt_of(world, e);
    int64_t x0 = (int64_t)ceil((s->x - s->radius) / sp);
    int64_t x1 = (int64_t)floor((s->x + s->radius) / sp);
    int64_t z0 = (int64_t)ceil((s->z - s->radius) / sp);
    int64_t z1 = (int64_t)floor((s->z + s->radius) / sp);
    for (gz = z0; gz <= z1; gz ++) {
        for (gx = x0; gx <= x1; gx ++) {
            double px = (double)gx * sp, pz = (double)gz * sp, change;
            double d = hypot(px - s->x, pz - s->z) / s->radius;
            double w = d < 1.0 ? (1.0 - d * d) * (1.0 - d * d) : 0.0;
            if (w <= 0.0 || !box_terrain_stroke_change(world, terrain, s, px, pz, &change) ||
                change == 0.0)
            {
                continue;
            }

            int32_t tx = (int32_t)(gx >= 0 ? gx / n : -((-gx + n - 1) / n));
            int32_t tz = (int32_t)(gz >= 0 ? gz / n : -((-gz + n - 1) / n));
            box_terrain_sculpt_tile_t *t = box_terrain_sculpt_ensure(sculpt, tx, tz);
            float *delta = &t->deltas[(gz - (int64_t)tz * n) * n + (gx - (int64_t)tx * n)];
            *delta = glm_clamp(*delta + (float)(change * w), -BOX_TERRAIN_SCULPT_RANGE,
                BOX_TERRAIN_SCULPT_RANGE);
            t->dirty = true;
            t->unsaved = true;
            sculpt->dirty = true;
            result = true;
        }
    }

    if (result) {
        box_terrain_watch_touch(world);
    }

done:
    return result;
}

/** Get the folder of the files of a sculpt, located from the working directory.
 *
 * @param world The world
 * @param e The entity of the sculpt
 * @return The folder, owned by the caller, NULL without one
 */
static char* box_terrain_sculpt_folder(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const TerrainSculpt *v = ecs_get(world, e, TerrainSculpt);

    return v && v->path && v->path[0] ? box_app_locate(v->path) : NULL;
}

/** Read the tiles of a sculpt from the PNG files of its folder, x_z.png each, unless they were
 * read from that folder before, so setting the TerrainSculpt again keeps the strokes since.
 *
 * @param world The world or a stage
 * @param e The entity of the sculpt
 * @return Tiles read
 */
static int32_t box_terrain_sculpt_load(
    ecs_world_t *world,
    ecs_entity_t e)
{
    const int32_t n = BOX_TERRAIN_SCULPT_TEXELS;
    char *folder = box_terrain_sculpt_folder(world, e);
    ecs_vec_t entries;
    int32_t i, j, result = 0;
    box_terrain_sculpt_t *sculpt = NULL;
    ecs_vec_init_t(NULL, &entries, box_file_entry_t, 0);
    if (!folder) {
        goto done;
    }

    sculpt = box_terrain_sculpt_of(world, e);
    if (sculpt->folder && !strcmp(sculpt->folder, folder)) {
        goto done;
    }

    ecs_os_free(sculpt->folder);
    sculpt->folder = ecs_os_strdup(folder);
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
            box_terrain_sculpt_tile_t *t = box_terrain_sculpt_ensure(sculpt, x, z);
            for (j = 0; j < n * n; j ++) {
                t->deltas[j] = box_terrain_sculpt_decode(&pixels[j * 4]);
            }

            t->dirty = true;
            t->unsaved = false;
            sculpt->dirty = true;
            result ++;
        } else {
            ecs_warn("terrain sculpt: cannot read %s as a %dx%d image", path, n, n);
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

/** Write the tiles of a sculpt changed since they were loaded or saved to the PNG files of its
 * folder, made when missing.
 *
 * @param world The world
 * @param e The entity of the sculpt
 * @return Whether every file was written
 */
static bool box_terrain_sculpt_save(
    ecs_world_t *world,
    ecs_entity_t e)
{
    const int32_t n = BOX_TERRAIN_SCULPT_TEXELS;
    char *folder = box_terrain_sculpt_folder(world, e);
    box_terrain_sculpt_t *sculpt = box_terrain_sculpt_get(world, e);
    uint8_t *pixels = ecs_os_malloc_n(uint8_t, n * n * 4);
    int32_t j;
    bool result = folder != NULL;
    if (!folder || !sculpt) {
        goto done;
    }

    mkdir(folder, 0755);
    ecs_map_iter_t it = ecs_map_iter(&sculpt->tiles);
    while (ecs_map_next(&it)) {
        box_terrain_sculpt_tile_t *t = ecs_map_ptr(&it);
        if (!t->unsaved) {
            continue;
        }

        for (j = 0; j < n * n; j ++) {
            box_terrain_sculpt_encode(t->deltas[j], &pixels[j * 4]);
        }

        char *path = flecs_asprintf("%s/%d_%d.png", folder, t->x, t->z);
        bool written = stbi_write_png(path, n, n, 4, pixels, n * 4) != 0;
        if (!written) {
            ecs_err("terrain sculpt: cannot write %s", path);
        }

        t->unsaved = !written;
        result = result && written;
        ecs_os_free(path);
    }

done:
    ecs_os_free(pixels);
    ecs_os_free(folder);

    return result;
}

/** Read the files of every set TerrainSculpt into its tiles.
 *
 * @param it The iterator of the observer
 */
static void BoxTerrainOnSculptSet(
    ecs_iter_t *it)
{
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        box_terrain_sculpt_load(it->stage, it->entities[i]);
    }
}

/** Free the tiles of TerrainSculptTiles values and delete the entities of their images.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti The type info
 */
static void box_terrain_sculpt_tiles_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TerrainSculptTiles *values = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_terrain_sculpt_free(values[i].sculpt);
        values[i].sculpt = NULL;
    }
}

/** Move TerrainSculptTiles values with their tiles.
 *
 * @param dst The values moved to
 * @param src The values moved from, left without tiles
 * @param count Number of values
 * @param ti The type info
 */
static void box_terrain_sculpt_tiles_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TerrainSculptTiles *to = dst, *from = src;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_terrain_sculpt_free(to[i].sculpt);
        to[i].sculpt = from[i].sculpt;
        from[i].sculpt = NULL;
    }
}

/** Copy TerrainSculptTiles: a copy starts without tiles.
 *
 * @param dst The values copied to
 * @param src The values copied from
 * @param count Number of values
 * @param ti The type info
 */
static void box_terrain_sculpt_tiles_copy(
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

/** Delete the images of the sculpt of an entity that loses its TerrainSculptTiles.
 *
 * @param it The iterator of the observer
 */
static void BoxTerrainOnSculptRemove(
    ecs_iter_t *it)
{
    const TerrainSculptTiles *values = ecs_field(it, TerrainSculptTiles, 0);
    int32_t i;
    if (ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        box_terrain_sculpt_t *sculpt = values[i].sculpt;
        if (sculpt && sculpt->container && ecs_is_alive(it->world, sculpt->container)) {
            ecs_delete(it->stage, sculpt->container);
        }
    }

done:
    return;
}

/** Get the entity and the point of a brush function from its arguments.
 *
 * @param argv The arguments: the entity, x, z and radius
 * @param out Receives the stroke
 * @return The entity
 */
static ecs_entity_t box_terrain_fn_stroke(
    const ecs_value_t *argv,
    box_terrain_stroke_t *out)
{
    out->x = *(const double*)argv[1].ptr;
    out->z = *(const double*)argv[2].ptr;
    out->radius = *(const double*)argv[3].ptr;
    out->strength = 1.0;

    return *(const ecs_entity_t*)argv[0].ptr;
}

/** Script function sculpt_raise(entity, x, z, radius, amount): add amount meters to the deltas
 * of the sculpt of the entity around x, z, true when a delta changed.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives whether a delta changed
 */
static void box_terrain_fn_sculpt_raise(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    box_terrain_stroke_t s = { .brush = BOX_TERRAIN_BRUSH_RAISE };
    ecs_entity_t e = box_terrain_fn_stroke(argv, &s);
    (void)argc;
    s.value = *(const double*)argv[4].ptr;
    *(bool*)result->ptr = box_terrain_stroke(ctx->world, e, &s);
}

/** Script function sculpt_flatten(entity, x, z, radius, height, strength): move the ground of
 * the sculpt of the entity around x, z toward height, true when a delta changed.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives whether a delta changed
 */
static void box_terrain_fn_sculpt_flatten(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    box_terrain_stroke_t s = { .brush = BOX_TERRAIN_BRUSH_FLATTEN };
    ecs_entity_t e = box_terrain_fn_stroke(argv, &s);
    (void)argc;
    s.value = *(const double*)argv[4].ptr;
    s.strength = glm_clamp(*(const double*)argv[5].ptr, 0.0, 1.0);
    *(bool*)result->ptr = box_terrain_stroke(ctx->world, e, &s);
}

/** Script function sculpt_smooth(entity, x, z, radius, strength): move the ground of the sculpt
 * of the entity around x, z toward the mean around each point, true when a delta changed.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives whether a delta changed
 */
static void box_terrain_fn_sculpt_smooth(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    box_terrain_stroke_t s = { .brush = BOX_TERRAIN_BRUSH_SMOOTH };
    ecs_entity_t e = box_terrain_fn_stroke(argv, &s);
    (void)argc;
    s.strength = glm_clamp(*(const double*)argv[4].ptr, 0.0, 1.0);
    *(bool*)result->ptr = box_terrain_stroke(ctx->world, e, &s);
}

/** Script function sculpt_save(entity): write the changed tiles of the sculpt of the entity to
 * its folder, true when every file was written.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives whether every file was written
 */
static void box_terrain_fn_sculpt_save(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    *(bool*)result->ptr = box_terrain_sculpt_save(ctx->world,
        *(const ecs_entity_t*)argv[0].ptr);
}

/** Register a brush function of the sculpts that takes an entity, x, z, radius and values.
 *
 * @param world The world
 * @param module The module entity
 * @param name Name of the function
 * @param first Name of the first value, NULL for none
 * @param second Name of the second value, NULL for none
 * @param callback The function
 */
static void box_terrain_sculpt_function(
    ecs_world_t *world,
    ecs_entity_t module,
    const char *name,
    const char *first,
    const char *second,
    ecs_function_callback_t callback)
{
    ecs_function_desc_t desc = {
        .name = name,
        .parent = module,
        .return_type = ecs_id(ecs_bool_t),
        .params = {
            { "entity", ecs_id(ecs_entity_t) },
            { "x", ecs_id(ecs_f64_t) },
            { "z", ecs_id(ecs_f64_t) },
            { "radius", ecs_id(ecs_f64_t) }
        },
        .callback = callback
    };
    if (first) {
        desc.params[4] = (ecs_script_parameter_t){ first, ecs_id(ecs_f64_t) };
    }

    if (second) {
        desc.params[5] = (ecs_script_parameter_t){ second, ecs_id(ecs_f64_t) };
    }

    ecs_function_init(world, &desc);
}

void box_terrain_sculpt_import(
    ecs_world_t *world)
{
    ecs_entity_t module = ecs_get_scope(world);
    box_owned_hooks(world, TerrainSculpt, BOX_OWNED_STR(TerrainSculpt, path));
    ECS_COMPONENT_DEFINE(world, TerrainSculptTiles);
    ecs_set_hooks(world, TerrainSculptTiles, {
        .ctor = flecs_default_ctor,
        .dtor = box_terrain_sculpt_tiles_dtor,
        .move = box_terrain_sculpt_tiles_move,
        .copy = box_terrain_sculpt_tiles_copy
    });
    ecs_add_pair(world, ecs_id(TerrainSculptTiles), EcsOnInstantiate, EcsDontInherit);
    box_terrain_nodes_import(world);

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnSculptSet" }),
        .query.terms = {{ .id = ecs_id(TerrainSculpt) }},
        .events = { EcsOnSet },
        .callback = BoxTerrainOnSculptSet
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnSculptRemove" }),
        .query.terms = {{ .id = ecs_id(TerrainSculptTiles) }},
        .events = { EcsOnRemove },
        .callback = BoxTerrainOnSculptRemove
    });

    box_terrain_sculpt_function(world, module, "sculpt_raise", "amount", NULL,
        box_terrain_fn_sculpt_raise);
    box_terrain_sculpt_function(world, module, "sculpt_flatten", "height", "strength",
        box_terrain_fn_sculpt_flatten);
    box_terrain_sculpt_function(world, module, "sculpt_smooth", "strength", NULL,
        box_terrain_fn_sculpt_smooth);
    ecs_function(world, {
        .name = "sculpt_save",
        .parent = module,
        .return_type = ecs_id(ecs_bool_t),
        .params = {{ "entity", ecs_id(ecs_entity_t) }},
        .callback = box_terrain_fn_sculpt_save
    });
}
