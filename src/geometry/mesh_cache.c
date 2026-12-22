/**
 * @file geometry/mesh_cache.c
 * @brief Reference counted cache of shape meshes keyed by shape and mesh key.
 */

#include "mesh_cache.h"

/** Surface vectors that shape a baked mesh, those before the material vectors */
#define BOX_BAKE_SURFACE_VECTORS (20)

/** Cached mesh */
typedef struct box_mesh_entry_t {
    box_mesh_t mesh;          /**< Mesh data */
    const box_shape_t *shape; /**< Shape that generated the mesh, NULL for a free slot */
    box_shape_key_t *key;     /**< Key the mesh was generated from: the key of the shape, and
                               *   the surface of a baked mesh after it */
    ecs_size_t key_size;      /**< Size of key */
    uint64_t hash;            /**< Hash of shape and key */
    uint32_t generation;      /**< Incremented each time the slot holds a new mesh */
    int32_t refs;             /**< Reference count */
    int32_t holds;            /**< References of modules that follow the mesh, part of refs */
    uint32_t next;            /**< Next handle with the same hash, 0 for none */
    void *value;              /**< Copy of the first shape value that acquired the mesh, to
                               *   generate its levels of detail from, NULL for none */
    uint32_t lod[BOX_LOD_LEVELS_MAX]; /**< Handle of each level of detail, 0 when not yet
                                       *   requested; lod[0] is not used */
    vec4 *params;             /**< Surface assets of the grid a baked mesh was sampled from,
                               *   read on the CPU; NULL for none */
    int32_t param_count;      /**< Number of vectors in params */
    bool baked;               /**< The mesh was sampled from a parametric surface */
    uint32_t check;           /**< box_mesh_check flags of the mesh */
} box_mesh_entry_t;

/** Mesh cache and shape registry */
struct box_mesh_cache_t {
    ecs_vec_t entries;   /**< box_mesh_entry_t, handle is index + 1 */
    ecs_vec_t free_list; /**< uint32_t handles of free entries */
    ecs_map_t lookup;    /**< Hash to the first handle with that hash */
    ecs_map_t shapes;    /**< Component to its registered box_shape_t* */
    int32_t alive;       /**< Number of live meshes */
    uint64_t releases;   /**< References dropped since the cache was created */
    box_mesh_cache_stats_t stats; /**< Counters since the cache was created */
};

/** Get the entry of a handle.
 *
 * @param cache The cache
 * @param handle The handle
 * @return The entry, NULL when the handle is out of range
 */
static box_mesh_entry_t* box_mesh_cache_entry(
    const box_mesh_cache_t *cache,
    uint32_t handle)
{
    box_mesh_entry_t *result = NULL;
    if (handle && (int32_t)handle <= ecs_vec_count(&cache->entries)) {
        result = ecs_vec_get_t(&cache->entries, box_mesh_entry_t, (int32_t)handle - 1);
    }

    return result;
}

/** Hash a shape and a key.
 *
 * @param shape The shape
 * @param key The key
 * @param key_size Size of the key
 * @return The hash
 */
static uint64_t box_mesh_cache_hash(
    const box_shape_t *shape,
    const box_shape_key_t *key,
    ecs_size_t key_size)
{
    uintptr_t ptr = (uintptr_t)shape;
    uint64_t hash = box_hash_bytes(BOX_HASH_SEED, &ptr, ECS_SIZEOF(ptr));

    return box_hash_bytes(hash, key, key_size);
}

/** Free the copy of the shape value of an entry.
 *
 * @param entry The entry
 */
static void box_mesh_cache_value_fini(
    box_mesh_entry_t *entry)
{
    if (entry->value) {
        if (entry->shape->value_fini) {
            entry->shape->value_fini(entry->value);
        }

        ecs_os_free(entry->value);
        entry->value = NULL;
    }
}

box_mesh_cache_t* box_mesh_cache_new(void)
{
    box_mesh_cache_t *cache = ecs_os_calloc_t(box_mesh_cache_t);
    ecs_vec_init_t(NULL, &cache->entries, box_mesh_entry_t, 0);
    ecs_vec_init_t(NULL, &cache->free_list, uint32_t, 0);
    ecs_map_init(&cache->shapes, NULL);
    ecs_map_init(&cache->lookup, NULL);

    return cache;
}

void box_mesh_cache_free(
    void *ctx)
{
    box_mesh_cache_t *cache = ctx;
    box_mesh_entry_t *entries = ecs_vec_first(&cache->entries);
    for (int32_t i = 0; i < ecs_vec_count(&cache->entries); i ++) {
        if (entries[i].shape) {
            box_mesh_cache_value_fini(&entries[i]);
            ecs_os_free(entries[i].key);
            ecs_os_free(entries[i].params);
        }

        box_mesh_fini(&entries[i].mesh);
    }

    ecs_map_iter_t it = ecs_map_iter(&cache->shapes);
    while (ecs_map_next(&it)) {
        ecs_os_free(ecs_map_ptr(&it));
    }

    ecs_vec_fini_t(NULL, &cache->entries, box_mesh_entry_t);
    ecs_vec_fini_t(NULL, &cache->free_list, uint32_t);
    ecs_map_fini(&cache->shapes);
    ecs_map_fini(&cache->lookup);
    ecs_os_free(cache);
}

box_mesh_cache_t* box_mesh_cache_of(
    const ecs_world_t *world)
{
    box_mesh_cache_t *result = NULL;
    const ecs_type_info_t *ti = NULL;
    if (ecs_id(ShapeMesh)) {
        ti = ecs_get_type_info(world, ecs_id(ShapeMesh));
    }

    if (ti) {
        result = ti->hooks.ctx;
    }

    return result;
}

/** Find the handle of a cached mesh.
 *
 * @param cache The cache
 * @param shape The shape
 * @param key The key
 * @param key_size Size of the key
 * @param hash The hash of shape and key
 * @return The handle, 0 when the mesh is not cached
 */
static uint32_t box_mesh_cache_find(
    const box_mesh_cache_t *cache,
    const box_shape_t *shape,
    const box_shape_key_t *key,
    ecs_size_t key_size,
    uint64_t hash)
{
    uint32_t result = 0;
    ecs_map_val_t *head = ecs_map_get(&cache->lookup, hash);
    uint32_t handle = head ? (uint32_t)*head : 0;
    while (handle) {
        box_mesh_entry_t *entry = box_mesh_cache_entry(cache, handle);
        if (entry->shape == shape && entry->key_size == key_size &&
            !ecs_os_memcmp(entry->key, key, key_size))
        {
            result = handle;
            break;
        }

        handle = entry->next;
    }

    return result;
}

/** Check whether a surface is one a mesh is baked from: a Sweep, Loft, Lathe, EllipsoidShell,
 * TorusShell or BeveledPrism, whose grid has (u, v, region) positions.
 *
 * @param surface The surface, NULL for none
 * @return Whether the grid is sampled on the surface
 */
static bool box_mesh_cache_bakes(
    const box_surface_data_t *surface)
{
    int kind = surface ? (int)surface->p[0][0] : 0;

    return kind >= 1 && kind <= 6;
}

/** Sample the (u, v, region) grid of a parametric shape on its surface in place: the vertices
 * get the positions and normals of the surface, surface_assets the material region of each
 * vertex, and the surface assets of the grid move to the entry, which keeps them for the CPU.
 *
 * @param entry The entry, with the grid mesh
 * @param surface The surface, its assets those of the grid
 */
static void box_mesh_cache_bake(
    box_mesh_entry_t *entry,
    const box_surface_data_t *surface)
{
    box_mesh_t *mesh = &entry->mesh;
    int32_t i, count = mesh->vertex_count;
    vec4 *regions = ecs_os_calloc_n(vec4, (count + 3) / 4);
    box_surface_data_t s = *surface;
    s.assets = mesh->surface_assets;
    s.asset_count = mesh->surface_asset_count;
    for (i = 0; i < count; i ++) {
        box_vertex_t *v = &mesh->vertices[i];
        int region = (int)v->position[2];
        int material = 2;
        box_surface_point(&s, region, v->position[0], v->position[1], v->position, v->normal);
        if (region == 0 || region == 1) {
            material = region;
        } else if (region == 2 || region == 3 || region == 8 || region == 9) {
            material = 3;
        }

        regions[i / 4][i % 4] = (float)material;
    }

    entry->params = mesh->surface_assets;
    entry->param_count = mesh->surface_asset_count;
    entry->baked = true;
    mesh->surface_assets = regions;
    mesh->surface_asset_count = (count + 3) / 4;
}

/** Look up or generate the mesh of a key and take a reference to it.
 *
 * @param cache The cache
 * @param shape The shape
 * @param in The shape value to generate the mesh from, its level and surface
 * @param key The key, of the key size of the shape, followed by the surface vectors of a baked
 * mesh
 * @param surface The surface to bake the mesh from, NULL for a mesh that is not baked
 * @return The mesh handle
 */
static uint32_t box_mesh_cache_insert(
    box_mesh_cache_t *cache,
    const box_shape_t *shape,
    const box_shape_input_t *in,
    box_mesh_key_t key,
    const box_surface_data_t *surface)
{
    ecs_size_t key_size = shape->desc.key_size +
        (surface ? ECS_SIZEOF(vec4) * BOX_BAKE_SURFACE_VECTORS : 0);
    const Courses *courses = key.courses;
    if (courses) {
        ecs_os_memcpy_t(key.buf->bytes + key_size, courses, Courses);
        key_size += ECS_SIZEOF(Courses);
        if (shape->desc.component == ecs_id(Box)) {
            ecs_os_memcpy_t(key.buf->bytes + key_size, in->value, Box);
            key_size += ECS_SIZEOF(Box);
        }
    }

    uint64_t hash = box_mesh_cache_hash(shape, &key.buf->key, key_size);
    uint32_t handle = box_mesh_cache_find(cache, shape, &key.buf->key, key_size, hash);
    if (!handle) {
        box_mesh_t mesh = {0};
        ecs_time_t start;
        ecs_os_get_time(&start);
        shape->desc.generate(in, &key.buf->key, &mesh);

        if (ecs_vec_count(&cache->free_list)) {
            handle = *ecs_vec_last_t(&cache->free_list, uint32_t);
            ecs_vec_remove_last(&cache->free_list);
        } else {
            *ecs_vec_append_t(NULL, &cache->entries, box_mesh_entry_t) = (box_mesh_entry_t){0};
            handle = (uint32_t)ecs_vec_count(&cache->entries);
        }

        ecs_map_val_t *head = ecs_map_get(&cache->lookup, hash);
        box_mesh_entry_t *entry = box_mesh_cache_entry(cache, handle);
        *entry = (box_mesh_entry_t){
            .mesh = mesh,
            .shape = shape,
            .key = ecs_os_memdup(key.buf->bytes, key_size),
            .key_size = key_size,
            .hash = hash,
            .generation = entry->generation + 1,
            .next = head ? (uint32_t)*head : 0
        };
        if (surface) {
            box_mesh_cache_bake(entry, surface);
        }

        if (courses && mesh.vertex_count) {
            box_mesh_courses(in, shape->desc.component, courses, &entry->mesh);
            if (surface) {
                int n = (entry->mesh.vertex_count + 3) / 4;
                entry->mesh.surface_assets = ecs_os_realloc_n(entry->mesh.surface_assets, vec4, n);
                ecs_os_memset_n(entry->mesh.surface_assets + entry->mesh.surface_asset_count,
                    0, vec4, n - entry->mesh.surface_asset_count);
                entry->mesh.surface_asset_count = n;
            }
        }

        box_mesh_bounds(&entry->mesh);
        entry->check = box_mesh_check(&entry->mesh);
        cache->stats.generated ++;
        cache->stats.generate_ms += ecs_time_measure(&start) * 1000.0;
        if (head) {
            *head = handle;
        } else {
            ecs_map_insert(&cache->lookup, hash, handle);
        }

        cache->alive ++;
    }

    box_mesh_cache_entry(cache, handle)->refs ++;

    return handle;
}

/** Get the surface and the key of a level of a shape value, the assets of the surface owned by
 * the caller.
 *
 * @param shape The shape
 * @param in Receives the input of the callbacks, with the value and the level set
 * @param surface Receives the surface, p[0][0] 0 for none
 * @param min Receives the minimum of the local bounds
 * @param max Receives the maximum of the local bounds
 * @param key Receives the key
 */
static void box_mesh_cache_prepare(
    const box_shape_t *shape,
    box_shape_input_t *in,
    box_surface_data_t *surface,
    vec3 min,
    vec3 max,
    box_shape_key_buf_t *key)
{
    in->world = shape->world;
    in->ctx = shape->desc.ctx;
    in->surface = NULL;
    ecs_os_memset_t(surface, 0, box_surface_data_t);
    ecs_os_memset_t(key, 0, box_shape_key_buf_t);
    glm_vec3_zero(min);
    glm_vec3_zero(max);
    if (shape->desc.surface) {
        shape->desc.surface(in, surface, min, max);
        in->surface = surface;
    }

    if (shape->desc.key) {
        shape->desc.key(in, &key->key);
    }
}

/** Write the surface vectors of a baked mesh after the key of its shape.
 *
 * @param shape The shape
 * @param key The key, with room for the surface vectors
 * @param surface The surface
 */
static void box_mesh_cache_bake_key(
    const box_shape_t *shape,
    box_shape_key_buf_t *key,
    const box_surface_data_t *surface)
{
    ecs_os_memcpy(&key->bytes[shape->desc.key_size], surface->p,
        ECS_SIZEOF(vec4) * BOX_BAKE_SURFACE_VECTORS);
}

uint32_t box_mesh_cache_acquire_surface(
    box_mesh_cache_t *cache,
    const box_shape_t *shape,
    box_shape_value_t value,
    box_surface_data_t *surface,
    vec3 min,
    vec3 max)
{
    box_shape_key_buf_t key;
    box_surface_data_t local;
    vec3 lmin, lmax;
    surface = surface ? surface : &local;
    min = min ? min : lmin;
    max = max ? max : lmax;
    box_shape_input_t in = { .value = value.ptr };
    box_mesh_cache_prepare(shape, &in, surface, min, max, &key);
    bool bake = box_mesh_cache_bakes(surface);
    if (bake) {
        box_mesh_cache_bake_key(shape, &key, surface);
    }

    uint32_t handle = box_mesh_cache_insert(cache, shape, &in,
        (box_mesh_key_t){&key, value.courses}, bake ? surface : NULL);
    ecs_os_free(surface->assets);
    surface->assets = NULL;
    surface->asset_count = 0;
    cache->stats.acquired ++;
    box_mesh_entry_t *entry = box_mesh_cache_entry(cache, handle);
    if (!value.courses && !entry->value && shape->desc.lod && shape->size > 0 &&
        (!shape->has_lod || shape->has_lod(value.ptr)))
    {
        entry->value = ecs_os_malloc(shape->size);
        if (shape->value_copy) {
            shape->value_copy(entry->value, value.ptr);
        } else {
            ecs_os_memcpy(entry->value, value.ptr, shape->size);
        }
    }

    if (surface->p[0][0] != 0.0f) {
        if (value.courses) {
            glm_vec3_minv(min, entry->mesh.min, min);
            glm_vec3_maxv(max, entry->mesh.max, max);
        }

        surface->assets = entry->baked ? entry->params : entry->mesh.surface_assets;
        surface->asset_count = entry->baked ? entry->param_count :
            entry->mesh.surface_asset_count;
    }

    return handle;
}

uint32_t box_mesh_cache_acquire(
    box_mesh_cache_t *cache,
    const box_shape_t *shape,
    const void *value)
{
    return box_mesh_cache_acquire_surface(cache, shape,
        (box_shape_value_t){.ptr = value}, NULL, NULL, NULL);
}

const box_shape_key_t* box_mesh_cache_key(
    const box_mesh_cache_t *cache,
    uint32_t handle)
{
    const box_shape_key_t *result = NULL;
    box_mesh_entry_t *entry = box_mesh_cache_entry(cache, handle);
    if (entry && entry->shape) {
        result = entry->key;
    }

    return result;
}

ecs_entity_t box_mesh_cache_component(
    const box_mesh_cache_t *cache,
    uint32_t handle)
{
    ecs_entity_t result = 0;
    box_mesh_entry_t *entry = box_mesh_cache_entry(cache, handle);
    if (entry && entry->shape) {
        result = entry->shape->desc.component;
    }

    return result;
}

void box_mesh_cache_keep(
    box_mesh_cache_t *cache,
    uint32_t handle)
{
    box_mesh_entry_t *entry = box_mesh_cache_entry(cache, handle);
    if (entry && entry->shape) {
        entry->refs ++;
    }
}

void box_mesh_cache_hold(
    box_mesh_cache_t *cache,
    uint32_t handle)
{
    box_mesh_entry_t *entry = box_mesh_cache_entry(cache, handle);
    if (entry && entry->shape) {
        entry->refs ++;
        entry->holds ++;
    }
}

void box_mesh_cache_unhold(
    box_mesh_cache_t *cache,
    uint32_t handle)
{
    box_mesh_entry_t *entry = box_mesh_cache_entry(cache, handle);
    if (entry && entry->shape && entry->holds > 0) {
        entry->holds --;
        box_mesh_cache_release(cache, handle);
    }
}

uint64_t box_mesh_cache_releases(
    const box_mesh_cache_t *cache)
{
    return cache ? cache->releases : 0;
}

int32_t box_mesh_cache_adopt(
    box_mesh_cache_t *cache,
    box_mesh_cache_t *from,
    ecs_vec_t *handles)
{
    int32_t i, result = 0;
    for (i = 0; i < ecs_vec_count(&from->entries); i ++) {
        box_mesh_entry_t *src = ecs_vec_get_t(&from->entries, box_mesh_entry_t, i);
        const box_shape_t *shape = src->shape && src->baked
            ? box_mesh_cache_shape(cache, src->shape->desc.component) : NULL;
        uint64_t hash = shape ? box_mesh_cache_hash(shape, src->key, src->key_size) : 0;
        uint32_t handle;
        ecs_map_val_t *head;
        box_mesh_entry_t *entry;
        if (!shape || box_mesh_cache_find(cache, shape, src->key, src->key_size, hash)) {
            continue;
        }

        if (ecs_vec_count(&cache->free_list)) {
            handle = *ecs_vec_last_t(&cache->free_list, uint32_t);
            ecs_vec_remove_last(&cache->free_list);
        } else {
            *ecs_vec_append_t(NULL, &cache->entries, box_mesh_entry_t) = (box_mesh_entry_t){0};
            handle = (uint32_t)ecs_vec_count(&cache->entries);
        }

        head = ecs_map_get(&cache->lookup, hash);
        entry = box_mesh_cache_entry(cache, handle);
        *entry = (box_mesh_entry_t){
            .mesh = src->mesh,
            .shape = shape,
            .key = ecs_os_memdup(src->key, src->key_size),
            .key_size = src->key_size,
            .hash = hash,
            .generation = entry->generation + 1,
            .refs = 1,
            .next = head ? (uint32_t)*head : 0,
            .params = src->params,
            .param_count = src->param_count,
            .baked = true,
            .check = src->check
        };
        src->mesh = (box_mesh_t){0};
        src->params = NULL;
        src->param_count = 0;
        if (head) {
            *head = handle;
        } else {
            ecs_map_insert(&cache->lookup, hash, handle);
        }

        *ecs_vec_append_t(NULL, handles, uint32_t) = handle;
        cache->alive ++;
        result ++;
    }

    return result;
}

int32_t box_mesh_cache_users(
    const box_mesh_cache_t *cache,
    uint32_t handle)
{
    int32_t result = 0;
    box_mesh_entry_t *entry = box_mesh_cache_entry(cache, handle);
    if (entry && entry->shape) {
        result = entry->refs - entry->holds;
    }

    return result;
}

/** Remove an entry from the hash chain it is part of.
 *
 * @param cache The cache
 * @param handle The handle of the entry
 */
static void box_mesh_cache_unlink(
    box_mesh_cache_t *cache,
    uint32_t handle)
{
    box_mesh_entry_t *entry = box_mesh_cache_entry(cache, handle);
    ecs_map_val_t *head = ecs_map_get(&cache->lookup, entry->hash);
    if (head && (uint32_t)*head == handle) {
        if (entry->next) {
            *head = entry->next;
        } else {
            ecs_map_remove(&cache->lookup, entry->hash);
        }
    } else if (head) {
        box_mesh_entry_t *prev = box_mesh_cache_entry(cache, (uint32_t)*head);
        while (prev && prev->next != handle) {
            prev = box_mesh_cache_entry(cache, prev->next);
        }

        if (prev) {
            prev->next = entry->next;
        }
    }
}

void box_mesh_cache_release(
    box_mesh_cache_t *cache,
    uint32_t handle)
{
    box_mesh_entry_t *entry = box_mesh_cache_entry(cache, handle);
    cache->releases ++;
    if (entry && entry->shape && !(-- entry->refs)) {
        uint32_t lod[BOX_LOD_LEVELS_MAX];
        ecs_os_memcpy_n(lod, entry->lod, uint32_t, BOX_LOD_LEVELS_MAX);
        box_mesh_cache_unlink(cache, handle);
        box_mesh_cache_value_fini(entry);
        box_mesh_fini(&entry->mesh);
        ecs_os_free(entry->key);
        ecs_os_free(entry->params);
        entry->key = NULL;
        entry->params = NULL;
        entry->param_count = 0;
        entry->baked = false;
        entry->shape = NULL;
        entry->next = 0;
        ecs_os_memset_n(entry->lod, 0, uint32_t, BOX_LOD_LEVELS_MAX);
        *ecs_vec_append_t(NULL, &cache->free_list, uint32_t) = handle;
        cache->alive --;

        lod[0] = handle;
        for (int32_t i = 1; i < BOX_LOD_LEVELS_MAX && lod[i]; i ++) {
            if (lod[i] != handle && lod[i] != lod[i - 1]) {
                box_mesh_cache_release(cache, lod[i]);
            }
        }
    }
}

const box_mesh_t* box_mesh_cache_get(
    const box_mesh_cache_t *cache,
    uint32_t handle)
{
    const box_mesh_t *result = NULL;
    box_mesh_entry_t *entry = box_mesh_cache_entry(cache, handle);
    if (entry && entry->shape) {
        result = &entry->mesh;
    }

    return result;
}

uint32_t box_mesh_cache_check(
    const box_mesh_cache_t *cache,
    uint32_t handle)
{
    uint32_t result = 0;
    box_mesh_entry_t *entry = box_mesh_cache_entry(cache, handle);
    if (entry && entry->shape) {
        result = entry->check;
    }

    return result;
}

int32_t box_mesh_cache_count(
    const box_mesh_cache_t *cache)
{
    return cache->alive;
}

void box_mesh_cache_stats(
    const box_mesh_cache_t *cache,
    box_mesh_cache_stats_t *stats)
{
    *stats = cache->stats;
}

box_shape_t* box_mesh_cache_add_shape(
    box_mesh_cache_t *cache,
    const box_shape_desc_t *desc)
{
    box_shape_t *result = NULL;
    if (ecs_map_get(&cache->shapes, desc->component)) {
        goto done;
    }

    result = ecs_os_calloc_t(box_shape_t);
    result->desc = *desc;
    if (!result->desc.key_size) {
        result->desc.key_size = ECS_SIZEOF(box_shape_key_t);
    }

    result->cache = cache;
    ecs_map_insert_ptr(&cache->shapes, desc->component, result);
done:
    return result;
}

box_shape_t* box_mesh_cache_shape(
    const box_mesh_cache_t *cache,
    ecs_entity_t component)
{
    return ecs_map_get_deref(&cache->shapes, box_shape_t, component);
}

uint32_t box_mesh_cache_lod(
    box_mesh_cache_t *cache,
    uint32_t handle,
    int32_t level)
{
    return box_mesh_cache_lod_for_view(cache, handle, level, false);
}

uint32_t box_mesh_cache_lod_for_view(
    box_mesh_cache_t *cache,
    uint32_t handle,
    int32_t level,
    bool projected)
{
    uint32_t result = handle;
    box_mesh_entry_t *entry = box_mesh_cache_entry(cache, handle);
    if (!entry || !entry->shape || !entry->value || level < 1 ||
        (!projected && entry->shape->distance_lod && !entry->shape->distance_lod(entry->key)))
    {
        goto done;
    }

    level = level < BOX_LOD_LEVELS_MAX ? level : BOX_LOD_LEVELS_MAX - 1;
    if (entry->lod[level]) {
        result = entry->lod[level];
        goto done;
    }

    uint32_t previous = box_mesh_cache_lod_for_view(cache, handle, level - 1, projected);
    entry = box_mesh_cache_entry(cache, handle);
    const box_shape_t *shape = entry->shape;
    void *value = entry->value;
    bool baked = entry->baked;
    box_shape_key_buf_t key;
    box_surface_data_t surface;
    vec3 min, max;
    box_shape_input_t in = { .value = value, .level = level };
    box_mesh_cache_prepare(shape, &in, &surface, min, max, &key);
    if (baked) {
        baked = box_mesh_cache_bakes(&surface);
        if (baked) {
            box_mesh_cache_bake_key(shape, &key, &surface);
        }
    }

    const box_mesh_entry_t *before = box_mesh_cache_entry(cache, previous);
    ecs_size_t key_size = shape->desc.key_size +
        (baked ? ECS_SIZEOF(vec4) * BOX_BAKE_SURFACE_VECTORS : 0);
    result = previous;
    if (baked == entry->baked && (before->key_size != key_size ||
        ecs_os_memcmp(before->key, key.bytes, key_size)))
    {
        int32_t count = before->mesh.index_count;
        result = box_mesh_cache_insert(cache, shape, &in,
            (box_mesh_key_t){&key, NULL}, baked ? &surface : NULL);
        int32_t reduced = box_mesh_cache_entry(cache, result)->mesh.index_count;
        if (result == handle) {
            box_mesh_cache_release(cache, result);
        } else if ((baked && !reduced) ||
            (!shape->authored_lods && shape->desc.lod_pixels > 0 && reduced >= count))
        {
            box_mesh_cache_release(cache, result);
            result = previous;
        }
    }

    ecs_os_free(surface.assets);
    box_mesh_cache_entry(cache, handle)->lod[level] = result;
done:
    return result;
}


void box_shape_mesh_release(
    box_mesh_cache_t *cache,
    const ShapeMesh *shape)
{
    box_mesh_cache_release(cache, shape->mesh);
}
