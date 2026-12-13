/**
 * @file pcg/place.c
 * @brief Placement of pcg.Area instances on the GPU: the tiles of each class around the foci,
 * their jobs batched per terrain and frame, and the records read back made instances by id.
 *
 * A tile of class c has the edge of a tile of level c of the terrain and runs again when the
 * program, the terrain tiles it samples or the objects it imports change. Nothing waits for the
 * GPU: a tile keeps its instances until the records of its next job arrive.
 */

#include "place_area.h"
#include "../terrain/tileset.h"
#include "../tile_terrain/tile_terrain.h"
#include <math.h>

/** Factor of the ring within which a placed tile stays */
#define BOX_PCG_KEEP (1.25)

/** Seconds of movement of the focus the tiles are placed ahead for */
#define BOX_PCG_LEAD (1.5)

/** Entries and records a job has room for first */
#define BOX_PCG_ENTRY_CAP (8192)
#define BOX_PCG_RECORD_CAP (4096)

/** Most entries or records of a job */
#define BOX_PCG_CAP_MAX (262144)

/** Words of the entries or the records of a batch at most, within the default WebGPU limits
 * of a storage binding */
#define BOX_PCG_BATCH_WORDS (8u * 1024u * 1024u)

/** Records the tiles out of the rings of an area keep at most */
#define BOX_PCG_CACHE_RECORDS (200000)

/** Instances the tiles of an area make per frame, at least one tile */
#define BOX_PCG_APPLY_BUDGET (4096)

/** Batches in flight at most */
#define BOX_PCG_FLIGHTS (3)

/** Frames a job that missed tiles of the terrain waits before it runs again */
#define BOX_PCG_RETRY (15)

/** Meters from a focus within which hybrid records are entities by default */
#define BOX_PCG_ENTITY_RADIUS (48.0)

/** Frames an area waits for a GPU backend to take its batches before it places on the CPU */
#define BOX_PCG_GPU_WAIT (8)

/** Part of a tile of its class the foci of the terrain may lag behind those of the rings */
#define BOX_PCG_FOCUS_SLACK (0.125)

/** A tile that waits for its job this frame */
typedef struct box_pcg_want_t {
    box_pcg_area_t *a;         /**< The area */
    box_pcg_tile_t *t;         /**< The tile */
} box_pcg_want_t;

/** A job of a batch in flight */
typedef struct box_pcg_ref_t {
    ecs_entity_t area;         /**< The area entity */
    uint64_t tile;             /**< Key of the tile */
    uint64_t inputs;           /**< Inputs of the job */
    uint32_t base;             /**< First word of its counters in the results */
    uint32_t entry_cap;        /**< Entries it had room for */
    uint32_t record_cap;       /**< Records it had room for */
} box_pcg_ref_t;

/** A batch in flight */
typedef struct box_pcg_flight_t {
    uint64_t serial;           /**< Serial of the batch */
    ecs_vec_t jobs;            /**< box_pcg_ref_t */
} box_pcg_flight_t;

/** The batches of the areas that place on the GPU */
typedef struct box_pcg_queue_t {
    ecs_vec_t outbox;          /**< box_pcg_batch_t queued for the GPU */
    ecs_vec_t inbox;           /**< box_pcg_result_t read back */
    ecs_vec_t flights;         /**< box_pcg_flight_t */
    ecs_vec_t wants;           /**< box_pcg_want_t of this frame */
    uint64_t serial;           /**< Serial of the last batch */
    int32_t batch_jobs;        /**< Jobs of a batch at most, 0 for BOX_PCG_BATCH_JOBS */
    uint32_t shuffle;          /**< Seed of the order of the jobs, 0 for by distance */
    uint64_t taken;            /**< Frame a GPU backend took batches in last, 0 for never */
    ecs_map_t levels;          /**< Key of a terrain tile to its box_terrain_tile_t* */
    ecs_entity_t levels_terrain; /**< Terrain of levels */
    uint64_t levels_frame;     /**< Frame levels was made in */
} box_pcg_queue_t;

/** Get the queue of the relations, made when missing.
 *
 * @param pw The relations
 * @return The queue
 */
static box_pcg_queue_t* box_pcg_queue_get(
    box_pcg_world_t *pw)
{
    if (!pw->queue) {
        pw->queue = ecs_os_calloc_t(box_pcg_queue_t);
        ecs_vec_init_t(NULL, &pw->queue->outbox, box_pcg_batch_t, 0);
        ecs_vec_init_t(NULL, &pw->queue->inbox, box_pcg_result_t, 0);
        ecs_vec_init_t(NULL, &pw->queue->flights, box_pcg_flight_t, 0);
        ecs_vec_init_t(NULL, &pw->queue->wants, box_pcg_want_t, 0);
        ecs_map_init(&pw->queue->levels, NULL);
    }

    return pw->queue;
}

/** Get the key of a tile of a class or a level.
 *
 * @param c The class or level
 * @param tx Column
 * @param tz Row
 * @return The key
 */
static uint64_t box_pcg_tile_key(
    int32_t c,
    int32_t tx,
    int32_t tz)
{
    uint64_t x = (uint64_t)((uint32_t)(tx + (1 << 29)) & 0x3FFFFFFFu);
    uint64_t z = (uint64_t)((uint32_t)(tz + (1 << 29)) & 0x3FFFFFFFu);

    return ((uint64_t)(c + 1) << 60) | (x << 30) | z;
}

/** Get the edge of the tiles of a class.
 *
 * @param p The placement
 * @param c The class
 * @return The edge in meters
 */
static double box_pcg_class_size(
    const box_pcg_gpu_area_t *p,
    int32_t c)
{
    return p->tile_size * (double)(1 << c);
}

/** Get how far beyond its tile the job of a class reads and lists objects.
 *
 * @param p The placement
 * @param c The class
 * @return The margin in meters
 */
static double box_pcg_class_margin(
    const box_pcg_gpu_area_t *p,
    int32_t c)
{
    const box_pcg_gpu_t *g = &p->program;
    double result = 0, read = g->read_reach > g->group_reach ? g->read_reach : g->group_reach;
    int32_t s;
    for (s = 0; s < BOX_PCG_STRATA; s ++) {
        result = g->need[c][s] > result ? g->need[c][s] : result;
    }

    return result + g->reach[c] + read;
}

/** Release the instances of a tile.
 *
 * @param world The world
 * @param a The area runtime
 * @param t The tile
 */
static void box_pcg_tile_hide(
    ecs_world_t *world,
    box_pcg_area_t *a,
    box_pcg_tile_t *t)
{
    const ecs_entity_t *e = ecs_vec_first_t(&t->entities, ecs_entity_t);
    int32_t i;
    for (i = 0; world && i < ecs_vec_count(&t->entities); i ++) {
        const ecs_map_val_t *owner = ecs_map_get(&a->owners, e[i]);
        if (owner && *owner == (ecs_map_val_t)t->key) {
            ecs_map_remove(&a->owners, e[i]);
            box_pcg_release(world, e[i], PcgPlaced);
            a->instances --;
        }
    }

    ecs_vec_clear(&t->entities);
    t->apply = ecs_vec_count(&t->records) > 0;
    if (t->visible) {
        a->visible -= t->visible;
        t->visible = 0;
        t->shown_revision ++;
    }
}

/** Free a tile.
 *
 * @param world The world, NULL when it is deleted
 * @param a The area runtime
 * @param t The tile
 */
static void box_pcg_tile_free(
    ecs_world_t *world,
    box_pcg_area_t *a,
    box_pcg_tile_t *t)
{
    box_pcg_tile_hide(world, a, t);
    ecs_vec_fini_t(NULL, &t->records, uint32_t);
    ecs_vec_fini_t(NULL, &t->entities, ecs_entity_t);
    ecs_vec_fini_t(NULL, &t->shown, uint8_t);
    ecs_os_free(t);
}

/** Find which records of a tile are entities and which draw without one.
 *
 * @param world The world
 * @param a The area runtime
 * @param p The placement
 * @param t The tile
 * @param entity Receives whether each record is an entity
 * @return Whether which records draw changed
 */
static bool box_pcg_tile_split(
    const ecs_world_t *world,
    const box_pcg_area_t *a,
    const box_pcg_gpu_area_t *p,
    box_pcg_tile_t *t,
    uint8_t *entity)
{
    const box_pcg_look_t *looks = ecs_vec_first_t(&p->looks, box_pcg_look_t);
    const uint32_t *w = ecs_vec_first_t(&t->records, uint32_t);
    int32_t i, n = ecs_vec_count(&t->records) / BOX_PCG_RECORD_WORDS;
    int32_t looked = ecs_vec_count(&p->looks), visible = 0;
    bool same = ecs_vec_count(&t->shown) == n;
    uint8_t *shown;
    ecs_vec_set_count_t(NULL, &t->shown, uint8_t, n);
    shown = ecs_vec_first_t(&t->shown, uint8_t);
    t->hybrid = false;
    for (i = 0; i < n; i ++) {
        const uint32_t *r = &w[i * BOX_PCG_RECORD_WORDS];
        int32_t item = (int32_t)r[BOX_PCG_REC_ITEM];
        const box_pcg_look_t *l = item >= 0 && item < looked ? &looks[item] : NULL;
        bool was = same && !shown[i];
        entity[i] = box_pcg_record_entity(world, a, p, r, was);
        uint8_t draw = !entity[i] && l && l->parts > 0;
        same = same && shown[i] == draw;
        shown[i] = draw;
        visible += draw;
        t->hybrid |= l && l->mode == BOX_PCG_HYBRID;
    }

    t->visible = visible;
    t->shown_revision += !same;

    return !same;
}

/** Make the records of a tile that are entities its instances, releasing those it no longer
 * has, and mark which records draw without an entity.
 *
 * @param world The world
 * @param a The area runtime
 * @param p The placement
 * @param t The tile
 * @param status Counts the instances made and deleted
 */
static void box_pcg_tile_show(
    ecs_world_t *world,
    box_pcg_area_t *a,
    box_pcg_gpu_area_t *p,
    box_pcg_tile_t *t,
    PcgStatus *status)
{
    const box_pcg_item_t *items = ecs_vec_first_t(&p->program.items, box_pcg_item_t);
    const uint32_t *w = ecs_vec_first_t(&t->records, uint32_t);
    int32_t i, n = ecs_vec_count(&t->records) / BOX_PCG_RECORD_WORDS;
    int32_t item_count = ecs_vec_count(&p->program.items);
    uint8_t *entity = ecs_os_malloc_n(uint8_t, n ? n : 1);
    ecs_vec_t placements, next;
    a->visible -= t->visible;
    box_pcg_tile_split(world, a, p, t, entity);
    a->visible += t->visible;
    ecs_vec_init_t(NULL, &placements, box_pcg_placement_t, n);
    ecs_vec_init_t(NULL, &next, ecs_entity_t, n);
    for (i = 0; i < n; i ++) {
        const uint32_t *r = &w[i * BOX_PCG_RECORD_WORDS];
        float f[7];
        int32_t item = (int32_t)r[BOX_PCG_REC_ITEM];
        if (!entity[i] || item < 0 || item >= item_count || !items[item].prefab) {
            continue;
        }

        ecs_os_memcpy_n(f, r, float, 7);
        uint64_t id = box_pcg_id_value((box_pcg_id_t){ r[BOX_PCG_REC_ID],
            r[BOX_PCG_REC_ID + 1] });
        const ecs_map_val_t *fi = items[item].node < 0 ? ecs_map_get(&p->fixed_ids, id) : NULL;
        const box_pcg_fixed_t *fx = fi ? ecs_vec_get_t(&p->fixed, box_pcg_fixed_t,
            (int32_t)*fi - 1) : NULL;
        if (items[item].node < 0 && !fx) {
            continue;
        }

        box_pcg_placement_t *pl = ecs_vec_append_t(NULL, &placements, box_pcg_placement_t);
        *pl = (box_pcg_placement_t){
            .id = id, .prefab = items[item].prefab, .item = item, .kinds = items[item].kinds,
            .tags = items[item].tags[0] ? items[item].tags : NULL, .group = -1,
            .p = { p->frame[0] + (double)f[0], p->frame[1] + (double)f[1],
                p->frame[2] + (double)f[2] },
            .r = { f[3], f[4], f[5] }, .s = { f[6], f[6], f[6] }
        };
        if (fx) {
            pl->s = fx->s;
            pl->s.y = fx->ground & BOX_PCG_GROUND_SKIRT ? f[6] : fx->s.y;
        }
    }

    ecs_os_free(entity);
    status->created += box_pcg_named_apply(world, a->entity, PcgPlaced, &placements, a->anchor,
        &next);
    ecs_map_t kept;
    ecs_map_init(&kept, NULL);
    const ecs_entity_t *e = ecs_vec_first_t(&next, ecs_entity_t);
    for (i = 0; i < ecs_vec_count(&next); i ++) {
        ecs_map_ensure(&kept, e[i]);
        ecs_map_val_t *owner = ecs_map_get(&a->owners, e[i]);
        if (!owner) {
            ecs_map_insert(&a->owners, e[i], (ecs_map_val_t)t->key);
            a->instances ++;
        } else {
            *owner = (ecs_map_val_t)t->key;
        }
    }

    const ecs_entity_t *old = ecs_vec_first_t(&t->entities, ecs_entity_t);
    for (i = 0; i < ecs_vec_count(&t->entities); i ++) {
        const ecs_map_val_t *owner = ecs_map_get(&a->owners, old[i]);
        if (!ecs_map_get(&kept, old[i]) && owner && *owner == (ecs_map_val_t)t->key) {
            ecs_map_remove(&a->owners, old[i]);
            box_pcg_release(world, old[i], PcgPlaced);
            status->deleted ++;
            a->instances --;
        }
    }

    ecs_map_fini(&kept);
    ecs_vec_fini_t(NULL, &t->entities, ecs_entity_t);
    t->entities = next;
    t->apply = false;
    ecs_vec_fini_t(NULL, &placements, box_pcg_placement_t);
}

/** Get the hash of what the program of an area is compiled from.
 *
 * @param world The world
 * @param pw The relations
 * @param config The area
 * @param a The area runtime
 * @param p The placement, its frame and tile size set
 * @return The hash
 */
static uint64_t box_pcg_place_inputs(
    const ecs_world_t *world,
    const box_pcg_world_t *pw,
    const PcgArea *config,
    const box_pcg_area_t *a,
    const box_pcg_gpu_area_t *p)
{
    uint64_t h = box_pcg_hash(a->revision, a->link, a->inputs);
    const box_pcg_prod_t *prods = ecs_vec_first_t(&a->program.prods, box_pcg_prod_t);
    int32_t i;
    for (i = 0; i < ecs_vec_count(&a->program.prods); i ++) {
        ecs_entity_t e = prods[i].when.tiles;
        const TileTerrain *t = e && ecs_is_alive(world, e) ? ecs_get(world, e, TileTerrain) :
            NULL;
        WorldTransform buf;
        const WorldTransform *wt = t ? box_transform_world(world, e, &buf) : NULL;
        if (t) {
            h = box_hash_bytes(h, t->tiles, t->tiles ? ecs_os_strlen(t->tiles) : 0);
            h = box_hash_bytes(h, ecs_vec_first(&t->kinds),
                ecs_vec_count(&t->kinds) * ECS_SIZEOF(TileKind));
            h = box_pcg_hash(h, (uint64_t)e, (uint64_t)box_tile_terrain_size(t));
        }

        if (wt) {
            h = box_hash_bytes(h, wt->position, ECS_SIZEOF(double) * 3);
        }
    }

    h = box_pcg_hash(h, a->shape_hash, (uint64_t)(uint32_t)a->seed);
    h = box_hash_bytes(h, p->frame, ECS_SIZEOF(double) * 3);
    h = box_hash_bytes(h, &p->tile_size, ECS_SIZEOF(double));
    h = box_pcg_hash(h, (uint64_t)config->materials, (uint64_t)p->terrain);
    for (i = 0; i < pw->kind_count; i ++) {
        h = box_pcg_hash(h, pw->kinds[i].shape_hash, (uint64_t)pw->kinds[i].entity);
    }

    return h;
}

/** Compile the program of an area when what it is compiled from changed, keep the levels of
 * its classes resident on its terrain and sample the terrain on the GPU.
 *
 * @param world The world
 * @param pw The relations
 * @param config The area
 * @param a The area runtime
 * @param p The placement
 * @return Whether it was compiled again
 */
static bool box_pcg_place_compile(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    const PcgArea *config,
    box_pcg_area_t *a,
    box_pcg_gpu_area_t *p)
{
    const Terrain *terrain = a->ground ? ecs_get(world, a->ground, Terrain) : NULL;
    int32_t i;
    bool result = false;
    p->terrain = terrain ? a->ground : 0;
    p->tile_size = terrain && terrain->tile_size > 0 ? (double)terrain->tile_size : 32.0;
    p->extent = terrain && terrain->extent > 0 ? (double)terrain->extent : 0.0;
    if (p->terrain) {
        box_terrain_origin(world, p->terrain, p->frame);
    }

    uint64_t inputs = box_pcg_place_inputs(world, pw, config, a, p);
    if (inputs == p->compiled) {
        goto done;
    }

    p->compiled = inputs;
    result = true;
    box_pcg_gpu_compile(world, pw, a, p->frame, p->tile_size, &p->program);
    uint64_t h = p->program.hash;
    const box_pcg_item_t *items = ecs_vec_first_t(&p->program.items, box_pcg_item_t);
    for (i = 0; i < ecs_vec_count(&p->program.items); i ++) {
        h = box_pcg_hash(h, items[i].prefab, items[i].kinds);
    }

    p->items = h;
    if (p->program.valid && p->terrain) {
        uint32_t levels = p->program.classes;
        box_terrain_retain(world, p->terrain, box_terrain_retained(world, p->terrain) | levels);
        if (TerrainSampled && !ecs_has_id(world, p->terrain, TerrainSampled)) {
            ecs_add_id(world, p->terrain, TerrainSampled);
        }
    }

done:
    return result;
}

/** Index the tiles of a terrain by level, column and row once per frame.
 *
 * @param world The world
 * @param pw The relations
 * @param q The queue
 * @param p The placement
 */
static void box_pcg_levels_index(
    const ecs_world_t *world,
    const box_pcg_world_t *pw,
    box_pcg_queue_t *q,
    const box_pcg_gpu_area_t *p)
{
    int32_t i, count = 0;
    if (q->levels_terrain == p->terrain && q->levels_frame == pw->frame) {
        goto done;
    }

    q->levels_terrain = p->terrain;
    q->levels_frame = pw->frame;
    ecs_map_clear(&q->levels);
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, p->terrain, &count);
    for (i = 0; i < count; i ++) {
        const box_terrain_tile_t *t = tiles[i];
        double size = (double)t->shape.size;
        if (size <= 0) {
            continue;
        }

        int32_t ix = (int32_t)floor((t->position[0] - p->frame[0]) / size);
        int32_t iz = (int32_t)floor((t->position[2] - p->frame[2]) / size);
        ecs_map_insert_ptr(&q->levels, box_pcg_tile_key(t->shape.level, ix, iz), tiles[i]);
    }

done:
    return;
}

/** Check that the tiles of a level of the terrain over a rectangle are on the GPU, and mix what
 * they hold into a hash. Tiles outside a bounded terrain have no ground and are not waited for.
 *
 * @param world The world
 * @param q The queue, its levels indexed
 * @param p The placement
 * @param level The level
 * @param r The rectangle in the frame of the terrain
 * @param h The hash, updated
 * @return Whether every tile is there
 */
static bool box_pcg_levels_ready(
    const ecs_world_t *world,
    const box_pcg_queue_t *q,
    const box_pcg_gpu_area_t *p,
    int32_t level,
    const double r[4],
    uint64_t *h)
{
    double size = box_pcg_class_size(p, level);
    int32_t x0 = (int32_t)floor(r[0] / size), x1 = (int32_t)floor(r[2] / size);
    int32_t z0 = (int32_t)floor(r[1] / size), z1 = (int32_t)floor(r[3] / size);
    int32_t x, z;
    bool result = true;
    for (z = z0; z <= z1 && result; z ++) {
        for (x = x0; x <= x1 && result; x ++) {
            const box_terrain_tile_t *t = ecs_map_get_deref(&q->levels, box_terrain_tile_t,
                box_pcg_tile_key(level, x, z));
            if (!box_terrain_overlaps(p->extent, size, x, z)) {
                continue;
            }

            result = t && t->ready && (t->enabled || t->resident);
            if (result) {
                *h = box_pcg_hash(*h, t->shape.texture, t->shape.control);
                *h = box_pcg_hash(*h, (uint64_t)(uint32_t)t->restacks,
                    (uint64_t)(uint32_t)t->reshapes);
                const TextureStatus *heights = ecs_get(world, t->shape.texture, TextureStatus);
                const TextureStatus *masks = t->shape.masks ?
                    ecs_get(world, t->shape.masks, TextureStatus) : NULL;
                *h = box_pcg_hash(*h, heights ? (uint64_t)(uint32_t)heights->revision : 0,
                    masks ? (uint64_t)(uint32_t)masks->revision : 0);
            }
        }
    }

    return result;
}

/** Add an import of a job.
 *
 * @param out The words, NULL to only hash
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
 * @param kinds Kinds of the object
 * @param level Stratum of the object plus one, 0 for an object placed by hand
 * @param job The job
 * @param h The hash, updated
 */
static void box_pcg_import_add(
    ecs_vec_t *out,
    float x,
    float z,
    uint64_t kinds,
    uint32_t level,
    uint32_t job,
    uint64_t *h)
{
    uint32_t w[BOX_PCG_ENTRY_WORDS] = {0};
    ecs_os_memcpy(&w[BOX_PCG_E_X], &x, ECS_SIZEOF(float));
    ecs_os_memcpy(&w[BOX_PCG_E_Z], &z, ECS_SIZEOF(float));
    w[BOX_PCG_E_KINDS] = (uint32_t)kinds;
    w[BOX_PCG_E_KINDS + 1] = (uint32_t)(kinds >> 32);
    w[BOX_PCG_E_LEVEL] = level;
    *h = box_hash_bytes(*h, w, ECS_SIZEOF(uint32_t) * BOX_PCG_ENTRY_WORDS);
    w[BOX_PCG_E_NEXT] = job;
    if (out) {
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, out, uint32_t, BOX_PCG_ENTRY_WORDS), w, uint32_t,
            BOX_PCG_ENTRY_WORDS);
    }
}

/** Gather the objects a job imports: the records of the coarser tiles of the area and the
 * objects placed by hand with the kinds its class reads.
 *
 * @param pw The relations
 * @param p The placement
 * @param t The tile of the job
 * @param job Index of the job in its batch
 * @param out Receives the imports, NULL to only check and hash
 * @param h The hash, updated
 * @return Whether the coarser tiles it reads have records
 */
static bool box_pcg_imports(
    const box_pcg_world_t *pw,
    const box_pcg_gpu_area_t *p,
    const box_pcg_tile_t *t,
    uint32_t job,
    ecs_vec_t *out,
    uint64_t *h)
{
    const box_pcg_gpu_t *g = &p->program;
    const box_pcg_item_t *items = ecs_vec_first_t(&g->items, box_pcg_item_t);
    uint64_t reads = g->reads[t->c];
    double m = box_pcg_class_margin(p, t->c);
    double r[4] = { t->rect[0] - m, t->rect[1] - m, t->rect[2] + m, t->rect[3] + m };
    int32_t c, x, z, i;
    bool result = true;
    for (c = t->c + 1; reads && c < BOX_PCG_CLASSES && result; c ++) {
        double size = box_pcg_class_size(p, c);
        if (!(g->classes & (1u << c))) {
            continue;
        }

        for (z = (int32_t)floor(r[1] / size); result && z <= (int32_t)floor(r[3] / size); z ++) {
            for (x = (int32_t)floor(r[0] / size); result && x <= (int32_t)floor(r[2] / size);
                x ++)
            {
                const box_pcg_tile_t *o = ecs_map_get_deref(&p->tiles, box_pcg_tile_t,
                    box_pcg_tile_key(c, x, z));
                double e = g->reach[c];
                if (!o && ((x + 1) * size < p->bounds[0] - e || x * size > p->bounds[2] + e ||
                    (z + 1) * size < p->bounds[1] - e || z * size > p->bounds[3] + e))
                {
                    continue;
                }

                result = o && o->inputs;
                const uint32_t *w = result ? ecs_vec_first_t(&o->records, uint32_t) : NULL;
                int32_t n = result ? ecs_vec_count(&o->records) / BOX_PCG_RECORD_WORDS : 0;
                *h = result ? box_pcg_hash(*h, o->key, o->generation) : *h;
                for (i = 0; i < n; i ++) {
                    const uint32_t *rec = &w[i * BOX_PCG_RECORD_WORDS];
                    const box_pcg_item_t *item = &items[rec[BOX_PCG_REC_ITEM]];
                    float px, pz;
                    ecs_os_memcpy(&px, &rec[BOX_PCG_REC_X], ECS_SIZEOF(float));
                    ecs_os_memcpy(&pz, &rec[BOX_PCG_REC_Z], ECS_SIZEOF(float));
                    if (item->node < 0 || !(item->kinds & reads) || px < r[0] || px > r[2] ||
                        pz < r[1] || pz > r[3] || !out)
                    {
                        continue;
                    }

                    uint32_t level = box_pcg_gpu_node(g, item->node)[BOX_PCG_N_STRATUM] + 1;
                    uint64_t ignore = 0;
                    box_pcg_import_add(out, px, pz, item->kinds, level, job, &ignore);
                }
            }
        }
    }

    ecs_map_iter_t it = ecs_map_iter(&pw->hand);
    while (reads && result && ecs_map_next(&it)) {
        const box_pcg_hand_t *o = ecs_map_ptr(&it);
        double x0 = o->x - p->frame[0], z0 = o->z - p->frame[2];
        if ((o->kinds & reads) && x0 >= r[0] && x0 <= r[2] && z0 >= r[1] && z0 <= r[3]) {
            box_pcg_import_add(out, (float)x0, (float)z0, o->kinds & reads, 0, job, h);
        }
    }

    return result;
}

/** Check whether a fixed point of an area concerns the job of a tile: its tile records it, or
 * the job imports it for its relations.
 *
 * @param p The placement
 * @param t The tile
 * @param f The fixed point
 * @param r The rectangle the job imports within, in the frame of the terrain
 * @param record Receives whether the tile records it
 * @return Whether it concerns the job
 */
static bool box_pcg_fixed_of(
    const box_pcg_gpu_area_t *p,
    const box_pcg_tile_t *t,
    const box_pcg_fixed_t *f,
    const double r[4],
    bool *record)
{
    double x = f->p.x - p->frame[0], z = f->p.z - p->frame[2];
    bool imported = (f->kinds & p->program.reads[t->c]) && x >= r[0] && x <= r[2] &&
        z >= r[1] && z <= r[3];
    *record = t->c == p->fixed_class && x >= t->rect[0] && x < t->rect[2] &&
        z >= t->rect[1] && z < t->rect[3];

    return imported || *record;
}

/** Find the slot of an anchor in a batch, added when missing.
 *
 * @param anchors The anchors of the batch
 * @param e The anchor entity, 0 for none
 * @return The slot plus one, 0 for none
 */
static uint32_t box_pcg_anchor_slot(
    ecs_vec_t *anchors,
    ecs_entity_t e)
{
    const ecs_entity_t *list = ecs_vec_first_t(anchors, ecs_entity_t);
    int32_t i, n = ecs_vec_count(anchors);
    for (i = 0; e && i < n && list[i] != e; i ++) { }
    if (e && i == n) {
        *ecs_vec_append_t(NULL, anchors, ecs_entity_t) = e;
    }

    return e ? (uint32_t)i + 1u : 0u;
}

/** Gather the fixed points of the job of a tile: those its tile records and those it imports,
 * and check that the gates of their anchors are evaluated.
 *
 * @param world The world
 * @param p The placement
 * @param t The tile
 * @param job Index of the job in its batch
 * @param fixed Receives the words of the fixed points it records, NULL to only check and hash
 * @param imports Receives the imports, NULL to only check and hash
 * @param anchors The anchors of the batch, NULL to only check and hash
 * @param h The hash, updated
 * @return Whether the gates of their anchors are evaluated
 */
static bool box_pcg_fixed_add(
    const ecs_world_t *world,
    const box_pcg_gpu_area_t *p,
    const box_pcg_tile_t *t,
    uint32_t job,
    ecs_vec_t *fixed,
    ecs_vec_t *imports,
    ecs_vec_t *anchors,
    uint64_t *h)
{
    const box_pcg_fixed_t *list = ecs_vec_first_t(&p->fixed, box_pcg_fixed_t);
    const int32_t *items = ecs_vec_first_t(&p->fixed_items, int32_t);
    double m = box_pcg_class_margin(p, t->c);
    double r[4] = { t->rect[0] - m, t->rect[1] - m, t->rect[2] + m, t->rect[3] + m };
    int32_t i;
    bool result = true, record;
    for (i = 0; i < ecs_vec_count(&p->fixed); i ++) {
        const box_pcg_fixed_t *f = &list[i];
        if (!box_pcg_fixed_of(p, t, f, r, &record)) {
            continue;
        }

        const TextureStatus *st = f->anchor ? ecs_get(world, f->anchor, TextureStatus) : NULL;
        if (f->anchor && (!st || st->state != LoadReady || !st->revision)) {
            result = false;
            break;
        }

        *h = box_pcg_hash(*h, f->id, st ? (uint64_t)(uint32_t)st->revision : 0);
        *h = box_hash_bytes(*h, &f->p, ECS_SIZEOF(Position) + ECS_SIZEOF(Rotation) +
            ECS_SIZEOF(Scale) + ECS_SIZEOF(float));
        *h = box_hash_bytes(*h, &f->ground, ECS_SIZEOF(uint32_t) + 2 * ECS_SIZEOF(float));
        if (!anchors) {
            continue;
        }

        uint32_t slot = box_pcg_anchor_slot(anchors, f->anchor);
        float x = (float)(f->p.x - p->frame[0]), z = (float)(f->p.z - p->frame[2]);
        if (record) {
            uint32_t *w = ecs_vec_grow_t(NULL, fixed, uint32_t, BOX_PCG_FIXED_WORDS);
            float v[7] = { x, z, (float)f->p.y, f->r.x, f->r.y, f->r.z, f->s.y };
            box_pcg_id_t id = { (uint32_t)f->id, (uint32_t)(f->id >> 32) };
            ecs_os_memcpy_n(w, v, float, 7);
            w[BOX_PCG_F_ITEM] = (uint32_t)items[i];
            w[BOX_PCG_F_ID] = id.lo;
            w[BOX_PCG_F_ID + 1] = id.hi;
            w[BOX_PCG_F_ANCHOR] = slot;
            w[BOX_PCG_F_JOB] = job;
            ecs_os_memcpy(&w[BOX_PCG_F_ALIGN], &f->align, ECS_SIZEOF(float));
            w[BOX_PCG_F_GROUND] = f->ground;
            ecs_os_memcpy(&w[BOX_PCG_F_HALF], &f->half, ECS_SIZEOF(float));
            ecs_os_memcpy(&w[BOX_PCG_F_HEADING], &f->heading, ECS_SIZEOF(float));
        }

        if ((f->kinds & p->program.reads[t->c]) && x >= r[0] && x <= r[2] && z >= r[1] &&
            z <= r[3])
        {
            uint64_t ignore = 0;
            box_pcg_import_add(imports, x, z, f->kinds & p->program.reads[t->c], 0, job,
                &ignore);
            uint32_t *e = ecs_vec_get_t(imports, uint32_t,
                ecs_vec_count(imports) - BOX_PCG_ENTRY_WORDS);
            e[BOX_PCG_E_ORIGIN] = slot;
        }
    }

    return result;
}

/** Take the fixed points of the layout of an area as the program of its jobs reads them: an
 * item for each prefab, kinds and tags, recorded by the tiles of the coarsest class the terrain
 * has.
 *
 * @param world The world
 * @param a The area runtime
 * @param p The placement, its program compiled
 * @param compiled Whether the program was compiled again
 */
static void box_pcg_fixed_sync(
    ecs_world_t *world,
    const box_pcg_area_t *a,
    box_pcg_gpu_area_t *p,
    bool compiled)
{
    box_pcg_gpu_t *g = &p->program;
    const Terrain *terrain = p->terrain ? ecs_get(world, p->terrain, Terrain) : NULL;
    int32_t laid = ecs_vec_count(&a->fixed), i, k, n = laid + ecs_vec_count(&a->stations);
    int32_t revision = a->fixed_revision + a->stations_revision, levels;
    if (!compiled && p->fixed_revision == revision) {
        goto done;
    }

    p->fixed_revision = revision;
    levels = terrain && terrain->levels > 0 ? terrain->levels : 6;
    p->fixed_class = (levels < BOX_PCG_NEAR_CLASSES ? levels : BOX_PCG_NEAR_CLASSES) - 1;
    ecs_vec_set_count_t(NULL, &g->items, box_pcg_item_t, g->base_items);
    ecs_vec_set_count_t(NULL, &p->fixed, box_pcg_fixed_t, n);
    ecs_vec_set_count_t(NULL, &p->fixed_items, int32_t, n);
    ecs_map_clear(&p->fixed_ids);
    if (laid) {
        ecs_os_memcpy_n(ecs_vec_first(&p->fixed), ecs_vec_first(&a->fixed), box_pcg_fixed_t,
            laid);
    }

    if (n > laid) {
        ecs_os_memcpy_n(ecs_vec_get_t(&p->fixed, box_pcg_fixed_t, laid),
            ecs_vec_first(&a->stations), box_pcg_fixed_t, n - laid);
    }

    const box_pcg_fixed_t *list = ecs_vec_first_t(&p->fixed, box_pcg_fixed_t);

    for (i = 0; i < n; i ++) {
        box_pcg_item_t *items = ecs_vec_first_t(&g->items, box_pcg_item_t);
        for (k = g->base_items; k < ecs_vec_count(&g->items); k ++) {
            if (items[k].prefab == list[i].prefab && items[k].kinds == list[i].kinds &&
                !ecs_os_memcmp(items[k].tags, list[i].tags, ECS_SIZEOF(list[i].tags)))
            {
                break;
            }
        }

        if (k == ecs_vec_count(&g->items)) {
            box_pcg_item_t *item = ecs_vec_append_t(NULL, &g->items, box_pcg_item_t);
            *item = (box_pcg_item_t){ .prefab = list[i].prefab, .kinds = list[i].kinds,
                .node = -1 };
            ecs_os_memcpy_n(item->tags, list[i].tags, ecs_entity_t, BOX_PCG_PLACE_KINDS);
        }

        ecs_vec_get_t(&p->fixed_items, int32_t, i)[0] = k;
        ecs_map_insert(&p->fixed_ids, list[i].id, (ecs_map_val_t)(i + 1));
    }

    if (n && p->terrain) {
        g->classes |= 1u << p->fixed_class;
        box_terrain_retain(world, p->terrain, box_terrain_retained(world, p->terrain) |
            (1u << p->fixed_class));
    }

    uint64_t h = g->hash;
    const box_pcg_item_t *items = ecs_vec_first_t(&g->items, box_pcg_item_t);
    for (i = 0; i < ecs_vec_count(&g->items); i ++) {
        h = box_pcg_hash(h, items[i].prefab, items[i].kinds);
    }

    p->items = h;
done:
    return;
}

/** Find the inputs of the job of a tile and whether what it reads is there.
 *
 * @param pw The relations
 * @param q The queue, its levels indexed
 * @param p The placement
 * @param t The tile
 */
static void box_pcg_tile_inputs(
    const box_pcg_world_t *pw,
    const box_pcg_queue_t *q,
    const box_pcg_gpu_area_t *p,
    box_pcg_tile_t *t)
{
    const box_pcg_root_t *roots = ecs_vec_first_t(&p->program.roots, box_pcg_root_t);
    double m = box_pcg_class_margin(p, t->c) + p->program.reach[t->c];
    int32_t i;
    for (i = 0; i < ecs_vec_count(&p->program.roots); i ++) {
        double l = (double)roots[i].lattice / (double)BOX_PCG_FIXED;
        m = m > box_pcg_class_margin(p, t->c) + l ? m : box_pcg_class_margin(p, t->c) + l;
    }

    double r[4] = { t->rect[0] - m, t->rect[1] - m, t->rect[2] + m, t->rect[3] + m };
    uint64_t h = box_pcg_hash(p->items, t->key, 0x91ACE5ull);
    t->ready = p->laid && box_pcg_levels_ready(pw->world, q, p, t->c, r, &h) &&
        box_pcg_imports(pw, p, t, 0, NULL, &h) &&
        box_pcg_fixed_add(pw->world, p, t, 0, NULL, NULL, NULL, &h);

    t->want = t->ready ? (h ? h : 1) : 0;
}

/** Get the distance from the foci to a rectangle.
 *
 * @param foci The foci, x and z of each
 * @param count Number of foci
 * @param r The rectangle
 * @return The distance
 */
static double box_pcg_foci_distance(
    const double *foci,
    int32_t count,
    const double r[4])
{
    double result = 1e30;
    int32_t i;
    for (i = 0; i < count; i ++) {
        double fx = foci[2 * i], fz = foci[2 * i + 1];
        double dx = fx < r[0] ? r[0] - fx : fx > r[2] ? fx - r[2] : 0;
        double dz = fz < r[1] ? r[1] - fz : fz > r[3] ? fz - r[3] : 0;
        double d = sqrt(dx * dx + dz * dz);
        result = d < result ? d : result;
    }

    return result;
}

/** Get the foci of the rings in the frame of the terrain: each focus and the first one where
 * its movement takes it, and track the movement.
 *
 * @param world The world
 * @param p The placement
 * @param out Receives x and z of each focus, room for BOX_PCG_FOCI + 1
 * @return Number of foci
 */
static int32_t box_pcg_place_foci(
    const ecs_world_t *world,
    box_pcg_gpu_area_t *p,
    double *out)
{
    box_world_focus_t foci[BOX_PCG_FOCI];
    int32_t i, count = box_world_focus(world, foci, BOX_PCG_FOCI);
    count = count < BOX_PCG_FOCI ? count : BOX_PCG_FOCI;
    for (i = 0; i < count; i ++) {
        out[2 * i] = foci[i].position[0] - p->frame[0];
        out[2 * i + 1] = foci[i].position[2] - p->frame[2];
    }

    double dt = (double)ecs_get_world_info(world)->delta_time;
    if (count && p->focused && dt > 0) {
        p->velocity[0] = (out[0] - p->focus[0]) / dt;
        p->velocity[1] = (out[1] - p->focus[1]) / dt;
    }

    if (count) {
        p->focus[0] = out[0];
        p->focus[1] = out[1];
        p->focused = true;
        out[2 * count] = out[0] + p->velocity[0] * BOX_PCG_LEAD;
        out[2 * count + 1] = out[1] + p->velocity[1] * BOX_PCG_LEAD;
        count ++;
    }

    return count;
}

/** Find the tiles the rings of the classes of an area hold, make those that are missing and
 * queue the jobs of those whose inputs changed.
 *
 * @param world The world
 * @param pw The relations
 * @param a The area runtime
 * @param p The placement
 * @param status Counts the tiles
 */
static void box_pcg_tiles_want(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    box_pcg_area_t *a,
    box_pcg_gpu_area_t *p,
    PcgStatus *status)
{
    box_pcg_queue_t *q = box_pcg_queue_get(pw);
    const box_pcg_root_t *roots = ecs_vec_first_t(&p->program.roots, box_pcg_root_t);
    double foci[2 * (BOX_PCG_FOCI + 1)], b[4] = { 1e30, 1e30, -1e30, -1e30 };
    int32_t count = box_pcg_place_foci(world, p, foci), c, i, x, z;
    ecs_os_memcpy_n(p->foci, foci, double, 2 * count);
    p->focus_count = count;
    for (i = 0; i < ecs_vec_count(&p->program.roots); i ++) {
        b[0] = roots[i].bounds[0] < b[0] ? roots[i].bounds[0] : b[0];
        b[1] = roots[i].bounds[1] < b[1] ? roots[i].bounds[1] : b[1];
        b[2] = roots[i].bounds[2] > b[2] ? roots[i].bounds[2] : b[2];
        b[3] = roots[i].bounds[3] > b[3] ? roots[i].bounds[3] : b[3];
    }

    const box_pcg_fixed_t *fl = ecs_vec_first_t(&p->fixed, box_pcg_fixed_t);
    for (i = 0; i < ecs_vec_count(&p->fixed); i ++) {
        double fx = fl[i].p.x - p->frame[0], fz = fl[i].p.z - p->frame[2];
        b[0] = fx < b[0] ? fx : b[0];
        b[1] = fz < b[1] ? fz : b[1];
        b[2] = fx > b[2] ? fx : b[2];
        b[3] = fz > b[3] ? fz : b[3];
    }

    ecs_os_memcpy_n(p->bounds, b, double, 4);
    box_pcg_levels_index(world, pw, q, p);
    for (c = 0; c < BOX_PCG_CLASSES && count; c ++) {
        double size = box_pcg_class_size(p, c), ring = size * BOX_PCG_RING;
        double m = box_pcg_class_margin(p, c) + p->program.reach[c];
        double range = box_terrain_level_range(world, p->terrain, c) * BOX_PCG_RANGE - 1.5 * m;
        ring = ring < range ? ring : range;
        ring = p->program.ring[c] > 0 && p->program.ring[c] < ring ? p->program.ring[c] : ring;
        if (!(p->program.classes & (1u << c)) || ring <= 0) {
            continue;
        }

        double read = box_pcg_class_margin(p, c) + p->program.reach[c];
        for (i = 0; i < ecs_vec_count(&p->program.roots); i ++) {
            double l = box_pcg_class_margin(p, c) + (double)roots[i].lattice / BOX_PCG_FIXED;
            read = l > read ? l : read;
        }

        double need = ring + size * (1.5 + BOX_PCG_FOCUS_SLACK) + read;
        if (need > box_terrain_retained_reach(world, p->terrain, c)) {
            box_terrain_retain_reach(world, p->terrain, c, need);
        }

        double lo[2] = { 1e30, 1e30 }, hi[2] = { -1e30, -1e30 };
        for (i = 0; i < count; i ++) {
            lo[0] = foci[2 * i] - ring < lo[0] ? foci[2 * i] - ring : lo[0];
            lo[1] = foci[2 * i + 1] - ring < lo[1] ? foci[2 * i + 1] - ring : lo[1];
            hi[0] = foci[2 * i] + ring > hi[0] ? foci[2 * i] + ring : hi[0];
            hi[1] = foci[2 * i + 1] + ring > hi[1] ? foci[2 * i + 1] + ring : hi[1];
        }

        double bx0 = b[0] - p->program.reach[c], bz0 = b[1] - p->program.reach[c];
        double bx1 = b[2] + p->program.reach[c], bz1 = b[3] + p->program.reach[c];
        lo[0] = lo[0] > bx0 ? lo[0] : bx0;
        lo[1] = lo[1] > bz0 ? lo[1] : bz0;
        hi[0] = hi[0] < bx1 ? hi[0] : bx1;
        hi[1] = hi[1] < bz1 ? hi[1] : bz1;
        for (z = (int32_t)floor(lo[1] / size); lo[1] <= hi[1] && z <= (int32_t)floor(hi[1] / size);
            z ++)
        {
            for (x = (int32_t)floor(lo[0] / size); lo[0] <= hi[0] &&
                x <= (int32_t)floor(hi[0] / size); x ++)
            {
                double tr[4] = { x * size, z * size, (x + 1) * size, (z + 1) * size };
                double d = box_pcg_foci_distance(foci, count, tr);
                uint64_t key = box_pcg_tile_key(c, x, z);
                box_pcg_tile_t *t = ecs_map_get_deref(&p->tiles, box_pcg_tile_t, key);
                if (d > ring && (!t || d > ring * BOX_PCG_KEEP)) {
                    continue;
                }

                if (!t) {
                    t = ecs_os_calloc_t(box_pcg_tile_t);
                    *t = (box_pcg_tile_t){ .key = key, .c = c, .tx = x, .tz = z,
                        .rect = { tr[0], tr[1], tr[2], tr[3] },
                        .entry_cap = BOX_PCG_ENTRY_CAP, .record_cap = BOX_PCG_RECORD_CAP };
                    ecs_vec_init_t(NULL, &t->records, uint32_t, 0);
                    ecs_vec_init_t(NULL, &t->entities, ecs_entity_t, 0);
                    ecs_vec_init_t(NULL, &t->shown, uint8_t, 0);
                    ecs_map_insert_ptr(&p->tiles, key, t);
                }

                t->wanted = true;
                t->distance = d;
            }
        }
    }

    ecs_map_iter_t it = ecs_map_iter(&p->tiles);
    while (ecs_map_next(&it)) {
        box_pcg_tile_t *t = ecs_map_ptr(&it);
        if (!t->wanted) {
            continue;
        }

        box_pcg_tile_inputs(pw, q, p, t);
        status->chunks ++;
        status->waiting += !t->ready;
        status->pending += t->want != t->inputs || !t->inputs;
        if (t->ready && t->want != t->inputs && !t->running && pw->frame >= t->retry) {
            *ecs_vec_append_t(NULL, &q->wants, box_pcg_want_t) = (box_pcg_want_t){ a, t };
        }
    }
}

/** Order tiles by distance, farthest first.
 *
 * @param a The first tile
 * @param b The second tile
 * @return The order
 */
static int box_pcg_far_cmp(
    const void *a,
    const void *b)
{
    const box_pcg_tile_t *ta = *(box_pcg_tile_t* const*)a, *tb = *(box_pcg_tile_t* const*)b;

    return (ta->distance < tb->distance) - (ta->distance > tb->distance);
}

/** Release the instances of the tiles out of the rings and drop the records of the farthest of
 * them beyond the cache.
 *
 * @param world The world
 * @param a The area runtime
 * @param p The placement
 */
static void box_pcg_tiles_trim(
    ecs_world_t *world,
    box_pcg_area_t *a,
    box_pcg_gpu_area_t *p)
{
    ecs_vec_t out;
    int32_t records = 0, i;
    ecs_vec_init_t(NULL, &out, box_pcg_tile_t*, 0);
    ecs_map_iter_t it = ecs_map_iter(&p->tiles);
    while (ecs_map_next(&it)) {
        box_pcg_tile_t *t = ecs_map_ptr(&it);
        if (!t->wanted) {
            if (ecs_vec_count(&t->entities) || t->visible) {
                box_pcg_tile_hide(world, a, t);
            }

            records += ecs_vec_count(&t->records) / BOX_PCG_RECORD_WORDS;
            *ecs_vec_append_t(NULL, &out, box_pcg_tile_t*) = t;
        }
    }

    box_pcg_tile_t **o = ecs_vec_first_t(&out, box_pcg_tile_t*);
    qsort(o, (size_t)ecs_vec_count(&out), sizeof(box_pcg_tile_t*), box_pcg_far_cmp);
    for (i = 0; i < ecs_vec_count(&out); i ++) {
        if (records <= BOX_PCG_CACHE_RECORDS && o[i]->inputs) {
            continue;
        }

        if (o[i]->running) {
            continue;
        }

        records -= ecs_vec_count(&o[i]->records) / BOX_PCG_RECORD_WORDS;
        ecs_map_remove(&p->tiles, o[i]->key);
        box_pcg_tile_free(world, a, o[i]);
    }

    ecs_vec_fini_t(NULL, &out, box_pcg_tile_t*);
}

/** Check whether a hybrid record of a tile crossed the entity radius of the foci.
 *
 * @param world The world
 * @param a The area runtime
 * @param p The placement
 * @param t The tile
 * @return Whether one did
 */
static bool box_pcg_tile_moved(
    const ecs_world_t *world,
    const box_pcg_area_t *a,
    const box_pcg_gpu_area_t *p,
    const box_pcg_tile_t *t)
{
    const box_pcg_look_t *looks = ecs_vec_first_t(&p->looks, box_pcg_look_t);
    const uint32_t *w = ecs_vec_first_t(&t->records, uint32_t);
    const uint8_t *shown = ecs_vec_first_t(&t->shown, uint8_t);
    int32_t i, n = ecs_vec_count(&t->records) / BOX_PCG_RECORD_WORDS;
    bool result = ecs_vec_count(&t->shown) != n;
    for (i = 0; i < n && !result; i ++) {
        const uint32_t *r = &w[i * BOX_PCG_RECORD_WORDS];
        int32_t item = (int32_t)r[BOX_PCG_REC_ITEM];
        if (item < 0 || item >= ecs_vec_count(&p->looks) || looks[item].mode != BOX_PCG_HYBRID ||
            !looks[item].parts)
        {
            continue;
        }

        result = box_pcg_record_entity(world, a, p, r, !shown[i]) == (shown[i] != 0);
    }

    return result;
}

/** Make the instances of the tiles in the rings whose records changed, nearest first, within
 * the budget of the frame.
 *
 * @param world The world
 * @param a The area runtime
 * @param p The placement
 * @param status Counts the instances
 */
static void box_pcg_tiles_show(
    ecs_world_t *world,
    box_pcg_area_t *a,
    box_pcg_gpu_area_t *p,
    PcgStatus *status)
{
    ecs_vec_t show;
    int32_t i, budget = BOX_PCG_APPLY_BUDGET;
    ecs_vec_init_t(NULL, &show, box_pcg_tile_t*, 0);
    ecs_map_iter_t it = ecs_map_iter(&p->tiles);
    while (ecs_map_next(&it)) {
        box_pcg_tile_t *t = ecs_map_ptr(&it);
        if (t->wanted && !t->apply && t->hybrid) {
            t->apply = box_pcg_tile_moved(world, a, p, t);
        }

        if (t->wanted && t->apply) {
            *ecs_vec_append_t(NULL, &show, box_pcg_tile_t*) = t;
        }
    }

    box_pcg_tile_t **o = ecs_vec_first_t(&show, box_pcg_tile_t*);
    qsort(o, (size_t)ecs_vec_count(&show), sizeof(box_pcg_tile_t*), box_pcg_far_cmp);
    for (i = ecs_vec_count(&show) - 1; i >= 0; i --) {
        int32_t n = ecs_vec_count(&o[i]->records) / BOX_PCG_RECORD_WORDS;
        if (budget < BOX_PCG_APPLY_BUDGET && n > budget) {
            break;
        }

        box_pcg_tile_show(world, a, p, o[i], status);
        budget -= n;
    }

    ecs_vec_fini_t(NULL, &show, box_pcg_tile_t*);
}

bool box_pcg_place_update(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    const PcgArea *config,
    box_pcg_area_t *a,
    PcgStatus *status)
{
    box_pcg_queue_t *q = box_pcg_queue_get(pw);
    box_pcg_gpu_area_t *p = a->place;
    bool result = true;
    if (!p) {
        p = a->place = ecs_os_calloc_t(box_pcg_gpu_area_t);
        box_pcg_gpu_init(&p->program);
        ecs_map_init(&p->tiles, NULL);
        ecs_vec_init_t(NULL, &p->fixed, box_pcg_fixed_t, 0);
        ecs_vec_init_t(NULL, &p->fixed_items, int32_t, 0);
        ecs_map_init(&p->fixed_ids, NULL);
        ecs_vec_init_t(NULL, &p->looks, box_pcg_look_t, 0);
        ecs_vec_init_t(NULL, &p->parts, box_pcg_part_t, 0);
        ecs_map_init(&p->promoted, NULL);
        p->created = pw->frame;
        p->fixed_revision = -1;
    }

    bool compiled = box_pcg_place_compile(world, pw, config, a, p);
    if (p->program.valid) {
        box_pcg_fixed_sync(world, a, p, compiled);
    }

    p->laid = a->laid && box_pcg_layout_ready(world, pw, a);
    if (!p->program.valid || !p->terrain) {
        if (!p->warned) {
            char *path = ecs_get_path(world, a->entity);
            ecs_warn("pcg: %s: the GPU cannot run its rules, placing on the CPU", path);
            ecs_os_free(path);
            p->warned = true;
        }

        result = false;
        goto done;
    }

    if (!q->taken && pw->frame > p->created + BOX_PCG_GPU_WAIT) {
        result = false;
        goto done;
    }

    p->active = true;
    p->entity_radius = config->entity_radius > 0 ? (double)config->entity_radius :
        BOX_PCG_ENTITY_RADIUS;
    bool relook = box_pcg_looks_update(world, pw, a->entity, p) || p->declared != a->declared;
    relook |= ecs_os_memcmp(p->applied, p->frame, ECS_SIZEOF(double) * 3) != 0;
    ecs_os_memcpy_n(p->applied, p->frame, double, 3);
    p->declared = a->declared;
    ecs_map_iter_t it = ecs_map_iter(&p->tiles);
    while (ecs_map_next(&it)) {
        box_pcg_tile_t *t = ecs_map_ptr(&it);
        t->wanted = false;
        t->apply |= relook && ecs_vec_count(&t->records) > 0;
    }

    box_pcg_tiles_want(world, pw, a, p, status);

    box_pcg_tiles_trim(world, a, p);
    box_pcg_tiles_show(world, a, p, status);
    status->evaluations = p->jobs;
    status->candidates = p->stats[0];
    status->thinned = p->stats[1];
    status->filtered = p->stats[2];
    status->strata = p->program.strata;
done:
    if (!result && p->active) {
        box_pcg_place_free(world, a);
    }

    return result;
}

/** Add the work ranges of the root scatters of a job for a dispatch: the lattice cells whose
 * candidates can place what the dispatch lists or records.
 *
 * @param p The placement
 * @param t The tile
 * @param job Index of the job
 * @param mode BOX_PCG_PASS_PRE or BOX_PCG_PASS_WALK
 * @param s The stratum
 * @param counted Roots whose candidates a dispatch counted, a bit each, updated
 * @param work The work ranges, appended
 * @param threads Threads of the dispatch, updated
 */
static void box_pcg_work_add(
    const box_pcg_gpu_area_t *p,
    const box_pcg_tile_t *t,
    uint32_t job,
    uint32_t mode,
    int32_t s,
    uint64_t *counted,
    ecs_vec_t *work,
    uint32_t *threads)
{
    const box_pcg_gpu_t *g = &p->program;
    const box_pcg_root_t *roots = ecs_vec_first_t(&g->roots, box_pcg_root_t);
    uint64_t bit = BOX_PCG_MASK_BIT(t->c, s);
    double ext = g->need[t->c][s] + g->reach[t->c];
    int32_t i;
    if (mode == BOX_PCG_PASS_PRE) {
        ext += g->reach[t->c] + g->group_reach;
    }

    for (i = 0; i < ecs_vec_count(&g->roots); i ++) {
        const box_pcg_root_t *root = &roots[i];
        const uint32_t *n = box_pcg_gpu_node(g, root->node);
        double l = (double)root->lattice / (double)BOX_PCG_FIXED;
        double r[4] = {
            t->rect[0] - ext > root->bounds[0] ? t->rect[0] - ext : root->bounds[0],
            t->rect[1] - ext > root->bounds[1] ? t->rect[1] - ext : root->bounds[1],
            t->rect[2] + ext < root->bounds[2] ? t->rect[2] + ext : root->bounds[2],
            t->rect[3] + ext < root->bounds[3] ? t->rect[3] + ext : root->bounds[3]
        };
        if (!(box_pcg_gpu_mask(n) & bit) || r[2] <= r[0] || r[3] <= r[1] || l <= 0) {
            continue;
        }

        int32_t x0 = (int32_t)floor(r[0] / l), x1 = (int32_t)floor(r[2] / l);
        int32_t z0 = (int32_t)floor(r[1] / l), z1 = (int32_t)floor(r[3] / l);
        uint32_t nx = (uint32_t)(x1 - x0 + 1), nz = (uint32_t)(z1 - z0 + 1);
        if ((double)nx * (double)nz > 4194304.0) {
            ecs_warn("pcg: a scatter of a GPU area has too many candidates per tile");
            continue;
        }

        uint32_t *w = ecs_vec_grow_t(NULL, work, uint32_t, BOX_PCG_WORK_WORDS);
        w[BOX_PCG_W0_JOB] = job;
        w[BOX_PCG_W0_NODE] = (uint32_t)root->node;
        w[BOX_PCG_W0_CELL] = (uint32_t)x0;
        w[BOX_PCG_W0_CELL + 1] = (uint32_t)z0;
        w[BOX_PCG_W0_SIZE] = nx;
        w[BOX_PCG_W0_SIZE + 1] = nz;
        w[BOX_PCG_W0_THREAD] = *threads;
        w[BOX_PCG_W0_COUNT] = mode == BOX_PCG_PASS_WALK && !(*counted & (1ull << (i & 63)));
        *counted |= mode == BOX_PCG_PASS_WALK ? 1ull << (i & 63) : 0;
        *threads += nx * nz;
    }
}

/** Write the words of a job.
 *
 * @param p The placement
 * @param t The tile
 * @param program First word of its program
 * @param entries First entry of its slab
 * @param records First word of its counters and records
 * @param out The words
 */
static void box_pcg_job_words(
    const box_pcg_gpu_area_t *p,
    const box_pcg_tile_t *t,
    uint32_t program,
    uint32_t entries,
    uint32_t records,
    uint32_t *out)
{
    const box_pcg_gpu_t *g = &p->program;
    double m = box_pcg_class_margin(p, t->c);
    float f[4] = { (float)t->rect[0], (float)t->rect[1], (float)t->rect[2], (float)t->rect[3] };
    float grid[3] = { (float)(t->rect[0] - m), (float)(t->rect[1] - m),
        (float)((t->rect[2] - t->rect[0] + 2.0 * m) / (double)BOX_PCG_GRID) };
    int32_t s;
    ecs_os_memset_n(out, 0, uint32_t, BOX_PCG_JOB_WORDS);
    out[BOX_PCG_J_PROGRAM] = program;
    out[BOX_PCG_J_CLASS] = (uint32_t)t->c;
    out[BOX_PCG_J_TILE] = (uint32_t)t->tx;
    out[BOX_PCG_J_TILE + 1] = (uint32_t)t->tz;
    ecs_os_memcpy_n(&out[BOX_PCG_J_CORE], f, float, 4);
    out[BOX_PCG_J_ENTRIES] = entries;
    out[BOX_PCG_J_ENTRY_CAP] = (uint32_t)t->entry_cap;
    out[BOX_PCG_J_RECORDS] = records;
    out[BOX_PCG_J_RECORD_CAP] = (uint32_t)t->record_cap;
    ecs_os_memcpy_n(&out[BOX_PCG_J_GRID], grid, float, 3);
    out[BOX_PCG_J_LEVEL] = (uint32_t)t->c;
    for (s = 0; s < BOX_PCG_STRATA; s ++) {
        float need = (float)g->need[t->c][s];
        float pre = (float)(g->need[t->c][s] + g->reach[t->c] + g->group_reach);
        ecs_os_memcpy(&out[BOX_PCG_J_NEED + s], &need, ECS_SIZEOF(float));
        ecs_os_memcpy(&out[BOX_PCG_J_PRE + s], &pre, ECS_SIZEOF(float));
    }
}

/** Add a dispatch to a batch.
 *
 * @param b The batch
 * @param mode BOX_PCG_PASS_*
 * @param s The stratum
 * @param first First word of its work ranges or imports, relative to its table
 * @param count Work ranges or imports
 * @param threads Threads
 */
static void box_pcg_pass_add(
    box_pcg_batch_t *b,
    uint32_t mode,
    int32_t s,
    uint32_t first,
    uint32_t count,
    uint32_t threads)
{
    uint32_t groups = (threads + 63u) / 64u;
    uint32_t wide = (groups < 65535u ? groups : 65535u) * 64u;
    uint32_t *w = ecs_vec_grow_t(NULL, &b->passes, uint32_t, BOX_PCG_PASS_WORDS);
    w[0] = mode;
    w[1] = (uint32_t)s;
    w[2] = first;
    w[3] = count;
    w[4] = threads;
    w[5] = wide ? wide : 64u;
    w[6] = (uint32_t)b->jobs;
    w[7] = 0;
}

/** Build a batch of the jobs of a terrain and queue it for the GPU.
 *
 * @param pw The relations
 * @param q The queue
 * @param wants The tiles of the jobs, of one terrain
 * @param count Number of jobs, at most BOX_PCG_BATCH_JOBS
 */
static void box_pcg_batch_build(
    box_pcg_world_t *pw,
    box_pcg_queue_t *q,
    const box_pcg_want_t *wants,
    int32_t count)
{
    box_pcg_batch_t *b = ecs_vec_append_t(NULL, &q->outbox, box_pcg_batch_t);
    box_pcg_flight_t *f = ecs_vec_append_t(NULL, &q->flights, box_pcg_flight_t);
    ecs_vec_t work, imports, fixed;
    uint32_t programs[BOX_PCG_BATCH_JOBS], entries = 0, records = 0, table, i, k;
    int32_t s, strata = 0;
    ecs_os_memset_t(b, 0, box_pcg_batch_t);
    ecs_vec_init_t(NULL, &b->inputs, uint32_t, 0);
    ecs_vec_init_t(NULL, &b->passes, uint32_t, 0);
    ecs_vec_init_t(NULL, &work, uint32_t, 0);
    ecs_vec_init_t(NULL, &imports, uint32_t, 0);
    ecs_vec_init_t(NULL, &fixed, uint32_t, 0);
    ecs_vec_init_t(NULL, &b->anchors, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &f->jobs, box_pcg_ref_t, count);
    b->serial = f->serial = ++ q->serial;
    b->terrain = wants[0].a->place->terrain;
    b->jobs = count;
    for (i = 0; i < (uint32_t)count; i ++) {
        const box_pcg_gpu_t *g = &wants[i].a->place->program;
        programs[i] = (uint32_t)ecs_vec_count(&b->inputs);
        for (k = 0; k < i; k ++) {
            if (wants[k].a == wants[i].a) {
                programs[i] = programs[k];
                break;
            }
        }

        if (k == i) {
            int32_t n = ecs_vec_count(&g->words);
            ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &b->inputs, uint32_t, n),
                ecs_vec_first(&g->words), uint32_t, n);
        }

        strata = g->strata > strata ? g->strata : strata;
    }

    table = (uint32_t)ecs_vec_count(&b->inputs);
    ecs_vec_grow_t(NULL, &b->inputs, uint32_t, count * BOX_PCG_JOB_WORDS);
    for (i = 0; i < (uint32_t)count; i ++) {
        box_pcg_tile_t *t = wants[i].t;
        uint64_t h = 0;
        box_pcg_job_words(wants[i].a->place, t, programs[i], entries, records,
            ecs_vec_get_t(&b->inputs, uint32_t, (int32_t)(table + i * BOX_PCG_JOB_WORDS)));
        box_pcg_imports(pw, wants[i].a->place, t, i, &imports, &h);
        box_pcg_fixed_add(pw->world, wants[i].a->place, t, i, &fixed, &imports, &b->anchors, &h);
        *ecs_vec_append_t(NULL, &f->jobs, box_pcg_ref_t) = (box_pcg_ref_t){
            .area = wants[i].a->entity, .tile = t->key, .inputs = t->want, .base = records,
            .entry_cap = (uint32_t)t->entry_cap, .record_cap = (uint32_t)t->record_cap };
        t->running = t->want;
        entries += (uint32_t)t->entry_cap;
        records += BOX_PCG_COUNTER_WORDS + (uint32_t)t->record_cap * BOX_PCG_RECORD_WORDS;
    }

    uint32_t heads = (uint32_t)count * BOX_PCG_HEAD_WORDS;
    box_pcg_pass_add(b, BOX_PCG_PASS_PREPARE, 0, 0, 0, heads);
    if (ecs_vec_count(&imports)) {
        box_pcg_pass_add(b, BOX_PCG_PASS_IMPORT, 0, 0,
            (uint32_t)(ecs_vec_count(&imports) / BOX_PCG_ENTRY_WORDS),
            (uint32_t)(ecs_vec_count(&imports) / BOX_PCG_ENTRY_WORDS));
    }

    if (ecs_vec_count(&fixed)) {
        box_pcg_pass_add(b, BOX_PCG_PASS_FIXED, 0, 0,
            (uint32_t)(ecs_vec_count(&fixed) / BOX_PCG_FIXED_WORDS),
            (uint32_t)(ecs_vec_count(&fixed) / BOX_PCG_FIXED_WORDS));
    }

    uint64_t counted[BOX_PCG_BATCH_JOBS] = {0};
    for (s = 0; s < strata; s ++) {
        uint32_t modes[2] = { BOX_PCG_PASS_PRE, BOX_PCG_PASS_WALK };
        for (k = 0; k < 2; k ++) {
            uint32_t first = (uint32_t)ecs_vec_count(&work), threads = 0;
            for (i = 0; i < (uint32_t)count; i ++) {
                const box_pcg_gpu_area_t *p = wants[i].a->place;
                if (modes[k] == BOX_PCG_PASS_PRE && !(p->program.grouped & (1u << s))) {
                    continue;
                }

                box_pcg_work_add(p, wants[i].t, i, modes[k], s, &counted[i], &work, &threads);
            }

            if (threads) {
                box_pcg_pass_add(b, modes[k], s, first,
                    ((uint32_t)ecs_vec_count(&work) - first) / BOX_PCG_WORK_WORDS, threads);
            }
        }
    }

    uint32_t at_work = (uint32_t)ecs_vec_count(&b->inputs);
    uint32_t at_imports = at_work + (uint32_t)ecs_vec_count(&work);
    uint32_t at_fixed = at_imports + (uint32_t)ecs_vec_count(&imports);
    if (ecs_vec_count(&work)) {
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &b->inputs, uint32_t, ecs_vec_count(&work)),
            ecs_vec_first(&work), uint32_t, ecs_vec_count(&work));
    }

    if (ecs_vec_count(&imports)) {
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &b->inputs, uint32_t, ecs_vec_count(&imports)),
            ecs_vec_first(&imports), uint32_t, ecs_vec_count(&imports));
    }

    if (ecs_vec_count(&fixed)) {
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &b->inputs, uint32_t, ecs_vec_count(&fixed)),
            ecs_vec_first(&fixed), uint32_t, ecs_vec_count(&fixed));
    }

    uint32_t *pw_words = ecs_vec_first_t(&b->passes, uint32_t);
    for (i = 0; i < (uint32_t)(ecs_vec_count(&b->passes) / BOX_PCG_PASS_WORDS); i ++) {
        uint32_t *w = &pw_words[i * BOX_PCG_PASS_WORDS];
        w[2] += w[0] == BOX_PCG_PASS_IMPORT ? at_imports :
            w[0] == BOX_PCG_PASS_FIXED ? at_fixed :
            w[0] == BOX_PCG_PASS_PREPARE ? 0 : at_work;
        w[7] = table;
    }

    b->entry_words = entries * BOX_PCG_ENTRY_WORDS;
    b->record_words = records;
    ecs_vec_fini_t(NULL, &work, uint32_t);
    ecs_vec_fini_t(NULL, &imports, uint32_t);
    ecs_vec_fini_t(NULL, &fixed, uint32_t);
}

/** Order the tiles that wait by terrain, then by distance.
 *
 * @param a The first tile
 * @param b The second tile
 * @return The order
 */
static int box_pcg_want_cmp(
    const void *a,
    const void *b)
{
    const box_pcg_want_t *wa = a, *wb = b;
    ecs_entity_t ta = wa->a->place->terrain, tb = wb->a->place->terrain;
    int result = (ta > tb) - (ta < tb);
    if (!result) {
        result = (wa->t->distance > wb->t->distance) - (wa->t->distance < wb->t->distance);
    }

    return result;
}

/** Order records by id.
 *
 * @param a The first record
 * @param b The second record
 * @return The order
 */
static int box_pcg_record_cmp(
    const void *a,
    const void *b)
{
    const uint32_t *ra = a, *rb = b;
    uint64_t ia = box_pcg_id_value((box_pcg_id_t){ ra[BOX_PCG_REC_ID], ra[BOX_PCG_REC_ID + 1] });
    uint64_t ib = box_pcg_id_value((box_pcg_id_t){ rb[BOX_PCG_REC_ID], rb[BOX_PCG_REC_ID + 1] });

    return (ia > ib) - (ia < ib);
}

/** Find the area runtime of an entity among the areas of this frame.
 *
 * @param pw The relations
 * @param e The area entity
 * @return The runtime, NULL when the area places no longer on the GPU
 */
static box_pcg_area_t* box_pcg_area_find(
    const box_pcg_world_t *pw,
    ecs_entity_t e)
{
    box_pcg_area_t **areas = ecs_vec_first_t(&pw->areas, box_pcg_area_t*);
    box_pcg_area_t *result = NULL;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&pw->areas) && !result; i ++) {
        result = areas[i]->entity == e && areas[i]->place && areas[i]->place->active ?
            areas[i] : NULL;
    }

    return result;
}

/** Take the counters and records of a job into its tile.
 *
 * @param pw The relations
 * @param ref The job
 * @param words The results of its batch, NULL when the batch failed
 * @param count Words of the results
 */
static void box_pcg_job_done(
    const box_pcg_world_t *pw,
    const box_pcg_ref_t *ref,
    const uint32_t *words,
    uint32_t count)
{
    box_pcg_area_t *a = box_pcg_area_find(pw, ref->area);
    box_pcg_tile_t *t = a ? ecs_map_get_deref(&a->place->tiles, box_pcg_tile_t, ref->tile) : NULL;
    if (!t || t->running != ref->inputs) {
        goto done;
    }

    t->running = 0;
    if (!words || ref->base + BOX_PCG_COUNTER_WORDS > count) {
        t->retry = pw->frame + 2;
        goto done;
    }

    const uint32_t *c = &words[ref->base];
    if (c[BOX_PCG_COUNT_MISSING]) {
        t->retry = pw->frame + BOX_PCG_RETRY;
        goto done;
    }

    if (c[BOX_PCG_COUNT_ENTRIES] > ref->entry_cap || c[BOX_PCG_COUNT_RECORDS] > ref->record_cap) {
        bool grown = false;
        if (c[BOX_PCG_COUNT_ENTRIES] > ref->entry_cap && t->entry_cap < BOX_PCG_CAP_MAX) {
            t->entry_cap *= 2;
            grown = true;
        }

        if (c[BOX_PCG_COUNT_RECORDS] > ref->record_cap && t->record_cap < BOX_PCG_CAP_MAX) {
            t->record_cap *= 2;
            grown = true;
        }

        if (grown) {
            goto done;
        }
    }

    uint32_t n = c[BOX_PCG_COUNT_RECORDS] < ref->record_cap ? c[BOX_PCG_COUNT_RECORDS] :
        ref->record_cap;
    if (ref->base + BOX_PCG_COUNTER_WORDS + n * BOX_PCG_RECORD_WORDS > count) {
        goto done;
    }

    const uint32_t *r = &c[BOX_PCG_COUNTER_WORDS];
    uint32_t *sorted = ecs_os_malloc_n(uint32_t, n ? n * BOX_PCG_RECORD_WORDS : 1);
    ecs_os_memcpy_n(sorted, r, uint32_t, n * BOX_PCG_RECORD_WORDS);
    qsort(sorted, n, sizeof(uint32_t) * BOX_PCG_RECORD_WORDS, box_pcg_record_cmp);
    bool same = (uint32_t)ecs_vec_count(&t->records) == n * BOX_PCG_RECORD_WORDS &&
        (!n || !ecs_os_memcmp(ecs_vec_first(&t->records), sorted,
        (ecs_size_t)(n * BOX_PCG_RECORD_WORDS * sizeof(uint32_t))));
    if (!same) {
        ecs_vec_set_count_t(NULL, &t->records, uint32_t, (int32_t)(n * BOX_PCG_RECORD_WORDS));
        if (n) {
            ecs_os_memcpy_n(ecs_vec_first(&t->records), sorted, uint32_t,
                n * BOX_PCG_RECORD_WORDS);
        }

        t->generation ++;
        t->apply = true;
    }

    ecs_os_free(sorted);
    t->inputs = ref->inputs;
    a->place->jobs ++;
    if (a->place->stats_frame != pw->frame) {
        ecs_os_memset_n(a->place->stats, 0, int32_t, 3);
        a->place->stats_frame = pw->frame;
    }

    a->place->stats[0] += (int32_t)c[BOX_PCG_COUNT_CANDIDATES];
    a->place->stats[1] += (int32_t)c[BOX_PCG_COUNT_THINNED];
    a->place->stats[2] += (int32_t)c[BOX_PCG_COUNT_FILTERED];
done:
    return;
}

void box_pcg_place_frame(
    ecs_world_t *world,
    box_pcg_world_t *pw)
{
    box_pcg_queue_t *q = pw->queue;
    int32_t i, k, start;
    (void)world;
    if (!q) {
        goto done;
    }

    box_pcg_result_t *res = ecs_vec_first_t(&q->inbox, box_pcg_result_t);
    for (i = 0; i < ecs_vec_count(&q->inbox); i ++) {
        box_pcg_flight_t *f = ecs_vec_first_t(&q->flights, box_pcg_flight_t);
        for (k = 0; k < ecs_vec_count(&q->flights); k ++) {
            if (f[k].serial != res[i].serial) {
                continue;
            }

            const box_pcg_ref_t *refs = ecs_vec_first_t(&f[k].jobs, box_pcg_ref_t);
            int32_t j;
            for (j = 0; j < ecs_vec_count(&f[k].jobs); j ++) {
                box_pcg_job_done(pw, &refs[j], res[i].words, res[i].count);
            }

            ecs_vec_fini_t(NULL, &f[k].jobs, box_pcg_ref_t);
            ecs_vec_remove_t(&q->flights, box_pcg_flight_t, k);
            break;
        }

        ecs_os_free(res[i].words);
    }

    ecs_vec_clear(&q->inbox);
    box_pcg_want_t *w = ecs_vec_first_t(&q->wants, box_pcg_want_t);
    int32_t count = ecs_vec_count(&q->wants);
    qsort(w, (size_t)count, sizeof(box_pcg_want_t), box_pcg_want_cmp);
    for (i = count - 1; q->shuffle && i > 0; i --) {
        uint32_t h = box_pcg_mix32(q->shuffle ^ box_pcg_mix32((uint32_t)i));
        int32_t j = (int32_t)(h % (uint32_t)(i + 1));
        box_pcg_want_t tmp = w[i];
        if (w[j].a->place->terrain == tmp.a->place->terrain) {
            w[i] = w[j];
            w[j] = tmp;
        }
    }

    int32_t per = q->batch_jobs > 0 && q->batch_jobs < BOX_PCG_BATCH_JOBS ? q->batch_jobs :
        BOX_PCG_BATCH_JOBS;
    for (start = 0; start < count && ecs_vec_count(&q->flights) < BOX_PCG_FLIGHTS; ) {
        int32_t end = start;
        uint64_t entry_words = 0, record_words = 0;
        while (end < count && end - start < per &&
            w[end].a->place->terrain == w[start].a->place->terrain)
        {
            entry_words += (uint64_t)w[end].t->entry_cap * BOX_PCG_ENTRY_WORDS;
            record_words += (uint64_t)w[end].t->record_cap * BOX_PCG_RECORD_WORDS;
            if (end > start && (entry_words > BOX_PCG_BATCH_WORDS ||
                record_words > BOX_PCG_BATCH_WORDS))
            {
                break;
            }

            end ++;
        }

        box_pcg_batch_build(pw, q, &w[start], end - start);
        start = end;
    }

    ecs_vec_clear(&q->wants);
done:
    return;
}

box_pcg_world_t* box_pcg_world_get(
    const ecs_world_t *world)
{
    ecs_entity_t system = ecs_lookup(world, "box.world.PcgUpdate");
    const ecs_system_t *sys = system ? ecs_system_get(world, system) : NULL;

    return sys ? sys->ctx : NULL;
}

void box_pcg_place_take(
    ecs_world_t *world,
    ecs_vec_t *out)
{
    box_pcg_world_t *pw = box_pcg_world_get(world);
    box_pcg_queue_t *q = pw ? box_pcg_queue_get(pw) : NULL;
    int32_t n = q ? ecs_vec_count(&q->outbox) : 0;
    ecs_vec_clear(out);
    if (q) {
        q->taken = pw->frame ? pw->frame : 1;
    }

    if (n) {
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, out, box_pcg_batch_t, n),
            ecs_vec_first(&q->outbox), box_pcg_batch_t, n);
        ecs_vec_clear(&q->outbox);
    }
}

void box_pcg_place_deliver(
    ecs_world_t *world,
    box_pcg_result_t *results,
    int32_t count)
{
    box_pcg_world_t *pw = box_pcg_world_get(world);
    int32_t i;
    for (i = 0; i < count; i ++) {
        if (pw) {
            *ecs_vec_append_t(NULL, &box_pcg_queue_get(pw)->inbox, box_pcg_result_t) = results[i];
        } else {
            ecs_os_free(results[i].words);
        }

        results[i].words = NULL;
    }
}

void box_pcg_place_order(
    ecs_world_t *world,
    int32_t jobs,
    uint32_t shuffle)
{
    box_pcg_world_t *pw = box_pcg_world_get(world);
    if (pw) {
        box_pcg_queue_get(pw)->batch_jobs = jobs;
        box_pcg_queue_get(pw)->shuffle = shuffle;
    }
}

void box_pcg_batch_fini(
    box_pcg_batch_t *b)
{
    ecs_vec_fini_t(NULL, &b->inputs, uint32_t);
    ecs_vec_fini_t(NULL, &b->passes, uint32_t);
    ecs_vec_fini_t(NULL, &b->anchors, ecs_entity_t);
}

void box_pcg_place_objects(
    const box_pcg_area_t *a,
    const double rect[4],
    int32_t limit,
    ecs_vec_t *out)
{
    const box_pcg_gpu_area_t *p = a->place;
    const box_pcg_item_t *items = p ? ecs_vec_first_t(&p->program.items, box_pcg_item_t) : NULL;
    ecs_map_iter_t it = p ? ecs_map_iter(&p->tiles) : (ecs_map_iter_t){0};
    int32_t i;
    while (p && ecs_map_next(&it)) {
        const box_pcg_tile_t *t = ecs_map_ptr(&it);
        const uint32_t *w = ecs_vec_first_t(&t->records, uint32_t);
        int32_t n = ecs_vec_count(&t->records) / BOX_PCG_RECORD_WORDS;
        if (t->rect[0] + p->frame[0] > rect[2] || t->rect[2] + p->frame[0] < rect[0] ||
            t->rect[1] + p->frame[2] > rect[3] || t->rect[3] + p->frame[2] < rect[1])
        {
            continue;
        }

        for (i = 0; i < n; i ++) {
            const uint32_t *r = &w[i * BOX_PCG_RECORD_WORDS];
            const box_pcg_item_t *item = &items[r[BOX_PCG_REC_ITEM]];
            int32_t stratum = item->node < 0 ? 0 : (int32_t)box_pcg_gpu_node(&p->program,
                item->node)[BOX_PCG_N_STRATUM];
            float f[3];
            ecs_os_memcpy_n(f, r, float, 3);
            double x = p->frame[0] + (double)f[0], z = p->frame[2] + (double)f[2];
            if (stratum >= limit || x < rect[0] || x > rect[2] || z < rect[1] || z > rect[3]) {
                continue;
            }

            *ecs_vec_append_t(NULL, out, box_pcg_object_t) = (box_pcg_object_t){
                .x = x, .z = z, .kinds = item->kinds, .stratum = stratum, .group = -1 };
        }
    }
}

ecs_entity_t box_pcg_promote(
    ecs_world_t *world,
    ecs_entity_t area,
    uint64_t id)
{
    box_pcg_world_t *pw = box_pcg_world_get(world);
    box_pcg_area_t *a = pw ? box_pcg_area_find(pw, area) : NULL;
    box_pcg_gpu_area_t *p = a ? a->place : NULL;
    ecs_entity_t result = 0;
    char name[32];
    ecs_map_iter_t it = p ? ecs_map_iter(&p->tiles) : (ecs_map_iter_t){0};
    while (p && !result && ecs_map_next(&it)) {
        box_pcg_tile_t *t = ecs_map_ptr(&it);
        const uint32_t *w = ecs_vec_first_t(&t->records, uint32_t);
        int32_t lo = 0, hi = ecs_vec_count(&t->records) / BOX_PCG_RECORD_WORDS - 1;
        while (t->wanted && lo <= hi) {
            int32_t mid = (lo + hi) / 2;
            const uint32_t *r = &w[mid * BOX_PCG_RECORD_WORDS];
            uint64_t v = box_pcg_id_value((box_pcg_id_t){ r[BOX_PCG_REC_ID],
                r[BOX_PCG_REC_ID + 1] });
            if (v == id) {
                PcgStatus status = {0};
                ecs_map_ensure(&p->promoted, id);
                box_pcg_tile_show(world, a, p, t, &status);
                box_pcg_slot_name(id, name);
                result = ecs_lookup_child(world, area, name);
                break;
            }

            if (v < id) {
                lo = mid + 1;
            } else {
                hi = mid - 1;
            }
        }
    }

    return result;
}

bool box_pcg_place_active(
    const box_pcg_area_t *a)
{
    return a->place && a->place->active;
}

void box_pcg_place_free(
    ecs_world_t *world,
    box_pcg_area_t *a)
{
    box_pcg_gpu_area_t *p = a->place;
    if (!p) {
        goto done;
    }

    ecs_map_iter_t it = ecs_map_iter(&p->tiles);
    while (ecs_map_next(&it)) {
        box_pcg_tile_free(world, a, ecs_map_ptr(&it));
    }

    ecs_map_fini(&p->tiles);
    ecs_map_fini(&p->fixed_ids);
    ecs_vec_fini_t(NULL, &p->fixed, box_pcg_fixed_t);
    ecs_vec_fini_t(NULL, &p->fixed_items, int32_t);
    box_pcg_looks_fini(p);
    box_pcg_gpu_fini(&p->program);
    ecs_os_free(p);
    a->place = NULL;
done:
    return;
}

void box_pcg_place_world_fini(
    box_pcg_world_t *pw)
{
    box_pcg_queue_t *q = pw->queue;
    int32_t i;
    if (!q) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&q->outbox); i ++) {
        box_pcg_batch_fini(ecs_vec_get_t(&q->outbox, box_pcg_batch_t, i));
    }

    for (i = 0; i < ecs_vec_count(&q->inbox); i ++) {
        ecs_os_free(ecs_vec_get_t(&q->inbox, box_pcg_result_t, i)->words);
    }

    for (i = 0; i < ecs_vec_count(&q->flights); i ++) {
        ecs_vec_fini_t(NULL, &ecs_vec_get_t(&q->flights, box_pcg_flight_t, i)->jobs,
            box_pcg_ref_t);
    }

    ecs_vec_fini_t(NULL, &q->outbox, box_pcg_batch_t);
    ecs_vec_fini_t(NULL, &q->inbox, box_pcg_result_t);
    ecs_vec_fini_t(NULL, &q->flights, box_pcg_flight_t);
    ecs_vec_fini_t(NULL, &q->wants, box_pcg_want_t);
    ecs_map_fini(&q->levels);
    ecs_os_free(q);
    pw->queue = NULL;
done:
    return;
}
