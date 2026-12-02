/**
 * @file animation/skin.c
 * @brief The Skin shape: the bakes of the Skin values of a world, the mesh and the surface of
 * a bake, and the system that bakes the values that are new or changed.
 */

#include "skin.h"
#include "../geometry/mesh_cache.h"

/** The bakes of the Skin values of a world */
typedef struct box_skin_world_t {
    ecs_map_t bakes;        /**< Hash of a Skin value to its box_skin_bake_t */
    ecs_query_t *query;     /**< The entities that own a Skin */
    bool work;              /**< A Skin or a clip was set since the bakes were checked */
    bool delivering;        /**< The system signals a bake, which is not a change of a Skin */
} box_skin_world_t;

/** Singleton that holds the bakes of the world */
typedef struct SkinWorld {
    box_skin_world_t *state; /**< The bakes, owned */
} SkinWorld;

static ECS_COMPONENT_DECLARE(SkinWorld);

/** Free the bakes of a world with its singleton.
 *
 * @param ptr The singletons
 * @param count Their number
 * @param ti The type info
 */
static void box_skin_world_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    SkinWorld *w = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_skin_world_t *s = w[i].state;
        if (!s) {
            continue;
        }

        ecs_map_iter_t it = ecs_map_iter(&s->bakes);
        while (ecs_map_next(&it)) {
            box_skin_bake_t *bake = ecs_map_ptr(&it);
            box_skin_bake_fini(bake);
            ecs_os_free(bake);
        }

        ecs_map_fini(&s->bakes);
        ecs_os_free(s);
        w[i].state = NULL;
    }
}

/** Get the bakes of a world.
 *
 * @param world The world
 * @return The bakes, NULL before the module is imported
 */
static box_skin_world_t* box_skin_world(
    const ecs_world_t *world)
{
    const SkinWorld *w = ecs_singleton_get(world, SkinWorld);

    return w ? w->state : NULL;
}

/** Hash a Skin value: its rig, clips, rate and blend. Never 0.
 *
 * @param skin The skin
 * @return The hash
 */
static uint64_t box_skin_hash(
    const Skin *skin)
{
    const ecs_entity_t *clips = ecs_vec_first(&skin->clips);
    uint64_t result = 0xCBF29CE484222325ull ^ skin->rig;
    float values[2] = { skin->rate, skin->blend };
    uint32_t bits[2];
    int32_t i;
    ecs_os_memcpy(bits, values, ECS_SIZEOF(bits));
    result = (result * 0x100000001B3ull) ^ bits[0];
    result = (result * 0x100000001B3ull) ^ bits[1];
    for (i = 0; i < ecs_vec_count(&skin->clips); i ++) {
        result = (result * 0x100000001B3ull) ^ clips[i];
    }

    result *= 0x100000001B3ull;

    return result ? result : 1;
}

/** Get the bake of a Skin value.
 *
 * @param world The world
 * @param skin The skin
 * @return The bake, NULL when the value was not baked
 */
static const box_skin_bake_t* box_skin_bake_of(
    const ecs_world_t *world,
    const Skin *skin)
{
    const box_skin_world_t *s = box_skin_world(world);
    ecs_map_val_t *val = s ? ecs_map_get(&s->bakes, box_skin_hash(skin)) : NULL;

    return val ? (const box_skin_bake_t*)(uintptr_t)*val : NULL;
}

int32_t box_skin_clip(
    const Skin *skin,
    ecs_entity_t clip)
{
    const ecs_entity_t *clips = ecs_vec_first(&skin->clips);
    int32_t i, count = ecs_vec_count(&skin->clips), result = -1;
    for (i = 0; i < count && result < 0 && clip; i ++) {
        result = clips[i] == clip ? i : -1;
    }

    return result;
}

/** Key of the mesh of a Skin: the hash of its value, the serial of its bake and its size, all
 * zero before the first bake.
 *
 * @param world The world
 * @param value The Skin
 * @param key The key
 */
static void box_skin_key(
    const ecs_world_t *world,
    const void *value,
    box_shape_key_t *key)
{
    const box_skin_bake_t *bake = box_skin_bake_of(world, value);
    if (bake && bake->levels[0].vertex_count) {
        uint64_t hash = box_skin_hash(value);
        key->i[0] = (int32_t)(uint32_t)(hash & 0xFFFFFFFFu);
        key->i[1] = (int32_t)(uint32_t)(hash >> 32);
        key->i[2] = (int32_t)bake->serial;
        key->i[3] = bake->levels[0].vertex_count;
    }
}

/** Key of a level of detail of a Skin: the key of the Skin with the size of the mesh of the
 * level and the level in f[0]. A level no shape of the rig has a mesh of its own at has the key
 * of the level before.
 *
 * @param world The world
 * @param value The Skin
 * @param level The level, from 1
 * @param key The key
 */
static void box_skin_lod(
    const ecs_world_t *world,
    const void *value,
    int32_t level,
    box_shape_key_t *key)
{
    const box_skin_bake_t *bake = box_skin_bake_of(world, value);
    level = level < BOX_LOD_LEVELS_MAX ? level : BOX_LOD_LEVELS_MAX - 1;
    while (bake && level > 0 && (bake->levels[level].same || !bake->levels[level].vertex_count)) {
        level --;
    }

    box_skin_key(world, value, key);
    if (bake && level > 0 && bake->levels[0].vertex_count) {
        key->i[3] = bake->levels[level].vertex_count;
        key->f[0] = (float)level;
    }
}

/** Copy a Skin kept by the mesh cache to make the levels of detail of its mesh from.
 *
 * @param dst The copy, uninitialized
 * @param src The Skin
 */
static void box_skin_value_copy(
    void *dst,
    const void *src)
{
    const Skin *skin = src;
    Skin *copy = dst;
    *copy = *skin;
    copy->clips = ecs_vec_copy_t(NULL, &skin->clips, ecs_entity_t);
}

/** Free a Skin copied with box_skin_value_copy.
 *
 * @param value The copy
 */
static void box_skin_value_fini(
    void *value)
{
    Skin *skin = value;
    ecs_vec_fini_t(NULL, &skin->clips, ecs_entity_t);
}

/** Generate the mesh of a level of detail of a Skin from its bake: the bind pose, the bones and
 * the material of each vertex as its data, and the poses of the clips as its surface assets.
 *
 * @param world The world
 * @param value The Skin
 * @param key The key
 * @param mesh The mesh
 */
static void box_skin_generate(
    const ecs_world_t *world,
    const void *value,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    const box_skin_bake_t *bake = box_skin_bake_of(world, value);
    int32_t i, at = (int32_t)key->f[0];
    const box_skin_level_t *level = bake && at >= 0 && at < BOX_LOD_LEVELS_MAX
        ? &bake->levels[at] : NULL;
    if (!level || !level->vertex_count || key->i[2] != (int32_t)bake->serial) {
        goto done;
    }

    mesh->vertices = ecs_os_memdup_n(level->vertices, box_vertex_t, level->vertex_count);
    mesh->indices = ecs_os_memdup_n(level->indices, uint32_t, level->index_count);
    mesh->vertex_count = mesh->vertex_capacity = level->vertex_count;
    mesh->index_count = mesh->index_capacity = level->index_count;
    for (i = 0; i < level->vertex_count; i ++) {
        const vec4 *d = &level->data[i * BOX_SKIN_DATA];
        box_mesh_vertex_data(mesh, i, d[0], d[1]);
        box_mesh_vertex_data_upper(mesh, i, d[2], d[3]);
    }

    mesh->surface_assets = ecs_os_memdup_n(bake->assets, vec4, bake->asset_count);
    mesh->surface_asset_count = bake->asset_count;
done:
    return;
}

/** Surface of a Skin: its kind and its bounds over every pose. The animation state of an
 * instance is written into its record by the renderer.
 *
 * @param world The world
 * @param value The Skin
 * @param data The surface
 * @param min The minimum of the bounds
 * @param max The maximum of the bounds
 */
static void box_skin_surface(
    const ecs_world_t *world,
    const void *value,
    box_surface_data_t *data,
    vec3 min,
    vec3 max)
{
    const box_skin_bake_t *bake = box_skin_bake_of(world, value);
    if (bake && bake->levels[0].vertex_count) {
        data->p[0][0] = BOX_SKIN_SURFACE;
        data->p[2][0] = -1.0f;
        data->assets = ecs_os_calloc_n(vec4, 1);
        data->asset_count = 1;
        glm_vec3_copy(ECS_CONST_CAST(float*, bake->min), min);
        glm_vec3_copy(ECS_CONST_CAST(float*, bake->max), max);
    }
}

/** Remember that a Skin was set, so the system checks its bake.
 *
 * @param it The iterator
 */
static void BoxSkinOnSet(
    ecs_iter_t *it)
{
    box_skin_world_t *s = box_skin_world(it->world);
    const Skin *skins = ecs_field(it, Skin, 0);
    int32_t i;
    for (i = 0; s && !s->delivering && i < it->count; i ++) {
        ecs_map_val_t *val = ecs_map_get(&s->bakes, box_skin_hash(&skins[i]));
        if (val) {
            ((box_skin_bake_t*)(uintptr_t)*val)->dirty = true;
        }

        s->work = true;
    }
}

/** Hash of the versions of the clips of a Skin, which changes when one of its clips or one of
 * their tracks changes.
 *
 * @param world The world
 * @param skin The skin
 * @return The hash
 */
static uint64_t box_skin_versions(
    const ecs_world_t *world,
    const Skin *skin)
{
    const ecs_entity_t *clips = ecs_vec_first(&skin->clips);
    uint64_t result = 0xCBF29CE484222325ull;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&skin->clips); i ++) {
        uint32_t version = clips[i] && ecs_is_alive(world, clips[i])
            ? box_animation_clip_version(world, clips[i]) : 0;
        result = (result * 0x100000001B3ull) ^ version;
    }

    return result;
}

/** Bake the value of a Skin when it has no bake, was set since its bake or one of its clips
 * or their tracks changed since.
 *
 * @param world The world
 * @param s The bakes
 * @param skin The skin
 * @return True when the value was baked
 */
static bool box_skin_update(
    ecs_world_t *world,
    box_skin_world_t *s,
    const Skin *skin)
{
    uint64_t hash = box_skin_hash(skin);
    uint64_t versions = box_skin_versions(world, skin);
    ecs_map_val_t *val = ecs_map_get(&s->bakes, hash);
    box_skin_bake_t *bake = val ? (box_skin_bake_t*)(uintptr_t)*val : NULL;
    bool result = !bake || bake->dirty || bake->clips != versions;
    if (!bake) {
        bake = ecs_os_calloc_t(box_skin_bake_t);
        ecs_map_insert_ptr(&s->bakes, hash, bake);
    }

    if (result) {
        Skin copy = *skin;
        copy.clips = ecs_vec_copy_t(NULL, &skin->clips, ecs_entity_t);
        box_skin_bake(world, &copy, bake);
        ecs_vec_fini_t(NULL, &copy.clips, ecs_entity_t);
        bake->serial ++;
        bake->clips = versions;
        bake->dirty = false;
    }

    return result;
}

/** Free the bakes of the values no Skin has anymore.
 *
 * @param s The bakes
 * @param used The hashes of the values of the Skin components of the world
 */
static void box_skin_prune(
    box_skin_world_t *s,
    const ecs_map_t *used)
{
    ecs_vec_t stale;
    int32_t i;
    ecs_vec_init_t(NULL, &stale, uint64_t, 0);
    ecs_map_iter_t it = ecs_map_iter(&s->bakes);
    while (ecs_map_next(&it)) {
        if (!ecs_map_get(used, ecs_map_key(&it))) {
            *ecs_vec_append_t(NULL, &stale, uint64_t) = ecs_map_key(&it);
        }
    }

    for (i = 0; i < ecs_vec_count(&stale); i ++) {
        uint64_t hash = *ecs_vec_get_t(&stale, uint64_t, i);
        box_skin_bake_t *bake = ecs_map_get_ptr(&s->bakes, hash);
        box_skin_bake_fini(bake);
        ecs_os_free(bake);
        ecs_map_remove(&s->bakes, hash);
    }

    ecs_vec_fini_t(NULL, &stale, uint64_t);
}

/** Bake the Skin values that are new or changed, and signal each entity that owns one so its
 * shape resolves to the mesh of the bake.
 *
 * The system is immediate: a bake reads an instance of its rig that it makes and deletes. It
 * returns at once while no Skin was set and no clip or track changed.
 *
 * @param it The iterator of the system
 */
static void BoxSkinBake(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_skin_world_t *s = box_skin_world(world);
    ecs_vec_t owners;
    int32_t i;
    if (!s || !s->work) {
        goto done;
    }

    s->work = false;
    ecs_vec_init_t(NULL, &owners, ecs_entity_t, 0);
    ecs_iter_t qit = ecs_query_iter(world, s->query);
    while (ecs_query_next(&qit)) {
        for (i = 0; i < qit.count; i ++) {
            *ecs_vec_append_t(NULL, &owners, ecs_entity_t) = qit.entities[i];
        }
    }

    ecs_map_t baked, used;
    ecs_map_init(&baked, NULL);
    ecs_map_init(&used, NULL);
    for (i = 0; i < ecs_vec_count(&owners); i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&owners, ecs_entity_t, i);
        const Skin *skin = ecs_is_alive(world, e) ? ecs_get(world, e, Skin) : NULL;
        if (!skin) {
            continue;
        }

        uint64_t hash = box_skin_hash(skin);
        ecs_map_ensure(&used, hash)[0] = 1;
        if (box_skin_update(world, s, skin)) {
            ecs_map_ensure(&baked, hash)[0] = 1;
        }

        if (ecs_map_get(&baked, hash)) {
            s->delivering = true;
            ecs_modified(world, e, Skin);
            s->delivering = false;
        }
    }

    box_skin_prune(s, &used);
    ecs_map_fini(&baked);
    ecs_map_fini(&used);
    ecs_vec_fini_t(NULL, &owners, ecs_entity_t);
done:
    return;
}

void box_skin_clip_changed(
    ecs_world_t *world)
{
    box_skin_world_t *s = box_skin_world(world);
    if (s) {
        s->work = true;
    }
}

void box_skin_import(
    ecs_world_t *world)
{
    box_skin_world_t *s = ecs_os_calloc_t(box_skin_world_t);
    ecs_map_init(&s->bakes, NULL);
    box_owned_hooks(world, Skin, BOX_OWNED_VEC(Skin, clips, ecs_entity_t));
    ecs_add_pair(world, ecs_id(Skin), EcsOnInstantiate, EcsInherit);

    ECS_COMPONENT_DEFINE(world, SkinWorld);
    ecs_set_hooks(world, SkinWorld, {
        .ctor = flecs_default_ctor,
        .dtor = box_skin_world_dtor
    });
    ecs_singleton_set(world, SkinWorld, { .state = s });

    s->query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "SkinQuery" }),
        .terms = {
            { .id = ecs_id(Skin), .src.id = EcsSelf, .inout = EcsIn },
            { .id = EcsPrefab, .oper = EcsOptional }
        }
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "SkinOnSet" }),
        .query.terms = {{ .id = ecs_id(Skin), .src.id = EcsSelf }},
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = { EcsOnSet },
        .callback = BoxSkinOnSet
    });

    box_shape_register(world, &(box_shape_desc_t){
        .component = ecs_id(Skin),
        .key_world = box_skin_key,
        .generate_world = box_skin_generate,
        .surface_world = box_skin_surface,
        .lod_world = box_skin_lod
    });

    box_shape_t *shape = box_mesh_cache_shape(box_mesh_cache_of(world), ecs_id(Skin));
    shape->value_copy = box_skin_value_copy;
    shape->value_fini = box_skin_value_fini;

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "SkinBake" }),
        .phase = EcsOnLoad,
        .run = BoxSkinBake,
        .immediate = true
    });
}
