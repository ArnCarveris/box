/**
 * @file render/impostor.c
 * @brief Bakes the octahedral atlases of the Impostor components and draws them on cards.
 *
 * An Impostor gets a scene of its own with a copy of its hierarchy at the origin. A view of a
 * bake is three captures of that scene into targets that exist for one packet, unlit, one per
 * channel (box_render_view_t.impostor), which the backend copies into the atlases.
 *
 * A bake swaps in its atlases after its last view; a source that changed is copied and baked
 * again, which the observers of the entities and textures its hash read tell. Every instance of
 * the prefab of a ready bake gets a card beyond Impostor.distance, a slot of the draws.
 */

#include "draw.h"
#include "variants.h"
#include "draw_store.h"
#include "captures.h"
#include "packet_probe.h"
#include "../geometry/mesh_cache.h"
#include "../spatial/spatial.h"
#include <float.h>
#include <math.h>

/** Target handles the impostor views cycle through */
#define BOX_IMPOSTOR_TARGETS (0x08000000u)

/** Frames a new copy waits before its bounds are read: its shapes resolve and enter the
 * spatial index in the frames after it is made */
#define BOX_IMPOSTOR_SETTLE (2)

/** Default ImpostorBudget.frames */
#define BOX_IMPOSTOR_BUDGET (8)

/** Smallest Impostor.resolution */
#define BOX_IMPOSTOR_RESOLUTION_MIN (16)

/** Deepest hierarchy or prefab chain the hash walks */
#define BOX_IMPOSTOR_DEPTH_MAX (32)

/** Value of a member that the sources of several impostors read */
#define BOX_IMPOSTOR_SHARED (UINT64_MAX)

/** Roughness of the material of the cards, which the atlases do not hold */
#define BOX_IMPOSTOR_ROUGHNESS (0.8f)

/** Clear color of the image of each channel: no albedo, a normal facing nowhere and the far
 * plane, all uncovered */
static const float box_impostor_clear[BOX_RENDER_IMPOSTOR_CHANNELS][4] = {
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.5f, 0.5f, 0.5f, 0.0f},
    {1.0f, 1.0f, 1.0f, 0.0f}
};

/** An entity member of a watched component, such as a map of PbrTextures */
typedef struct box_impostor_ref_t {
    ecs_size_t offset;          /**< Offset of the member in the component */
    int32_t count;              /**< Elements of the member */
} box_impostor_ref_t;

/** A component the hash reads */
typedef struct box_impostor_watch_t {
    bool resolved;              /**< refs holds the entity members of the component */
    ecs_vec_t refs;             /**< box_impostor_ref_t, the entity members of the component */
} box_impostor_watch_t;

/** Bake state of one Impostor */
typedef struct box_impostor_t {
    ecs_entity_t scene;         /**< Scene root of the copy */
    ecs_entity_t copy;          /**< Root of the copy of the hierarchy */
    uint64_t hash;              /**< Hash of the source when the copy was made */
    bool changed;               /**< A member changed since the source was hashed */
    ecs_vec_t members;          /**< ecs_entity_t, members the hash of the source registered */
    bool rebake;                /**< box_impostor_rebake asked for a bake */
    int32_t settle;             /**< Frames until the bounds of the copy are read */
    bool baking;                /**< A bake is in progress */
    int64_t first_frame, last_frame, next; /**< Next view of the bake in progress */
    int32_t frames;             /**< Views per axis of the bake in progress */
    int32_t resolution;         /**< Pixels of a view of the bake in progress */
    bool hemisphere;            /**< The bake in progress covers the upper hemisphere */
    uint32_t front[BOX_RENDER_IMPOSTOR_CHANNELS]; /**< Atlases of the last bake, 0 for none */
    uint32_t back[BOX_RENDER_IMPOSTOR_CHANNELS];  /**< Atlases of the bake in progress */
    vec3 min;                   /**< Bounds of the copy the bake in progress frames */
    vec3 max;                   /**< Bounds of the copy the bake in progress frames */
    ecs_time_t started;         /**< When the first view of the bake in progress was sent */
    ImpostorStatus status;      /**< Status last written */
    bool status_dirty;          /**< The status changed since it was written */
    ecs_entity_t card;          /**< Prefab with the mesh and material of the cards, 0 for none */
    ecs_vec_t added;            /**< ecs_entity_t, instances the prefab gained since the
                                 *   cards were matched to them */
    bool dirty;                 /**< Every instance of the prefab is matched to the cards in
                                 *   the next extract */
    vec3 extent;                /**< Half extents of the bounds the last bake framed */
    int32_t card_revision;      /**< Bake revision whose grid the card mesh holds */
    float distance, view_height; /**< Impostor.distance the ranges of the cards have, -1 for none */
    float fade;                 /**< Impostor.fade the ranges of the cards have */
} box_impostor_t;

/** An atlas to write to a file */
typedef struct box_impostor_read_t {
    uint32_t atlas;             /**< Texture handle */
    char *path;                 /**< File, owned */
} box_impostor_read_t;

/** Private component of an Impostor that owns its bake state, added with it */
typedef struct RenderImpostor {
    box_impostor_t *state;      /**< The bake state, NULL until the extract follows it */
} RenderImpostor;

static ECS_COMPONENT_DECLARE(RenderImpostor);

/** Tag of the scene root of an impostor, whose entities get no card */
static ECS_TAG_DECLARE(RenderImpostorScene);

/** Impostor state of a world */
typedef struct box_impostors_t {
    ecs_map_t watched;          /**< Components the hash reads, to box_impostor_watch_t */
    ecs_map_t members;          /**< Entities and textures the hashes read, mapped to their
                                 *   impostor or BOX_IMPOSTOR_SHARED */
    bool observing;             /**< The observers of the members exist */
    bool work;                  /**< Something changed, bakes or waits for the next packet */
    bool changed;               /**< A member every impostor shares changed, so they all hash
                                 *   their sources again in the next extract */
    ecs_vec_t sent;             /**< uint32_t, targets the previous packet created */
    ecs_vec_t released;         /**< uint32_t, atlases to destroy in the next packet */
    ecs_vec_t reads;            /**< box_impostor_read_t to add to the next packet */
    ecs_query_t *query;         /**< Impostor and RenderImpostor, prefabs included */
    ecs_vec_t entities;         /**< ecs_entity_t, the impostors of the extract, collected
                                 *   before it makes entities */
    uint32_t next_texture;      /**< Counter of atlas handles */
    uint32_t next_target;       /**< Counter of target handles */
    int32_t generation;         /**< Backend generation of the last packet */
} box_impostors_t;

/** Singleton that owns the impostor state of a world */
typedef struct RenderImpostors {
    box_impostors_t *impostors; /**< The state */
} RenderImpostors;

static ECS_COMPONENT_DECLARE(RenderImpostors);

/** Free the state of an impostor.
 *
 * @param imp The impostor
 */
static void box_impostor_free(
    box_impostor_t *imp)
{
    ecs_vec_fini_t(NULL, &imp->added, ecs_entity_t);
    ecs_vec_fini_t(NULL, &imp->members, ecs_entity_t);
    ecs_os_free(imp);
}

/** Queue the atlases of an impostor for release in the next packet.
 *
 * @param s The impostor state of the world
 * @param imp The impostor
 */
static void box_impostor_release(
    box_impostors_t *s,
    const box_impostor_t *imp)
{
    int32_t c;
    for (c = 0; c < BOX_RENDER_IMPOSTOR_CHANNELS; c ++) {
        if (imp->front[c]) {
            *ecs_vec_append_t(NULL, &s->released, uint32_t) = imp->front[c];
        }

        if (imp->back[c]) {
            *ecs_vec_append_t(NULL, &s->released, uint32_t) = imp->back[c];
        }
    }
}

/** Free the impostor state.
 *
 * @param ptr The state
 */
static void box_render_impostors_free(
    void *ptr)
{
    box_impostors_t *s = ptr;
    int32_t j;
    for (j = 0; j < ecs_vec_count(&s->reads); j ++) {
        ecs_os_free(ecs_vec_get_t(&s->reads, box_impostor_read_t, j)->path);
    }

    ecs_map_iter_t it = ecs_map_iter(&s->watched);
    while (ecs_map_next(&it)) {
        box_impostor_watch_t *w = ecs_map_ptr(&it);
        ecs_vec_fini_t(NULL, &w->refs, box_impostor_ref_t);
        ecs_os_free(w);
    }

    ecs_map_fini(&s->watched);
    ecs_map_fini(&s->members);
    ecs_vec_fini_t(NULL, &s->sent, uint32_t);
    ecs_vec_fini_t(NULL, &s->released, uint32_t);
    ecs_vec_fini_t(NULL, &s->reads, box_impostor_read_t);
    ecs_vec_fini_t(NULL, &s->entities, ecs_entity_t);
    ecs_os_free(s);
}

/** Get the impostor state of a world.
 *
 * @param world The world
 * @return The state, NULL when box.render is not imported
 */
static box_impostors_t* box_impostors_get(
    const ecs_world_t *world)
{
    const RenderImpostors *c = ecs_id(RenderImpostors)
        ? ecs_singleton_get(world, RenderImpostors)
        : NULL;

    return c ? c->impostors : NULL;
}

/** Get the bake state of an impostor.
 *
 * @param world The world
 * @param e The entity with Impostor
 * @return The state, NULL for none
 */
static box_impostor_t* box_impostor_of(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const RenderImpostor *r = e && ecs_is_alive(world, e)
        ? ecs_get(world, e, RenderImpostor)
        : NULL;

    return r ? r->state : NULL;
}

/** Sign of a value, 1 for 0.
 *
 * @param v The value
 * @return 1 or -1
 */
static float box_impostor_sign(
    float v)
{
    return v >= 0.0f ? 1.0f : -1.0f;
}

void box_impostor_frame_direction(
    int32_t frames,
    bool hemisphere,
    int32_t x,
    int32_t y,
    vec3 out)
{
    float n = frames > 1 ? (float)(frames - 1) : 1.0f;
    float ex = 2.0f * (float)x / n - 1.0f;
    float ey = 2.0f * (float)y / n - 1.0f;
    if (hemisphere) {
        float tx = (ex + ey) * 0.5f;
        float ty = (ex - ey) * 0.5f;
        out[0] = tx;
        out[1] = 1.0f - fabsf(tx) - fabsf(ty);
        out[2] = ty;
    } else {
        out[0] = ex;
        out[1] = 1.0f - fabsf(ex) - fabsf(ey);
        out[2] = ey;
        if (out[1] < 0.0f) {
            float ox = out[0];
            out[0] = (1.0f - fabsf(out[2])) * box_impostor_sign(ox);
            out[2] = (1.0f - fabsf(ox)) * box_impostor_sign(out[2]);
        }
    }

    glm_vec3_normalize(out);
}

void box_impostor_frame_of(
    int32_t frames,
    bool hemisphere,
    const vec3 dir,
    int32_t *x,
    int32_t *y)
{
    vec3 d = { dir[0], dir[1], dir[2] };
    float ex, ey, n = frames > 1 ? (float)(frames - 1) : 1.0f;
    float l1;
    if (hemisphere && d[1] < 0.0f) {
        d[1] = 0.0f;
    }

    l1 = fabsf(d[0]) + fabsf(d[1]) + fabsf(d[2]);
    if (l1 <= 0.0f) {
        d[1] = 1.0f;
        l1 = 1.0f;
    }

    glm_vec3_scale(d, 1.0f / l1, d);
    if (hemisphere) {
        ex = d[0] + d[2];
        ey = d[0] - d[2];
    } else if (d[1] < 0.0f) {
        ex = (1.0f - fabsf(d[2])) * box_impostor_sign(d[0]);
        ey = (1.0f - fabsf(d[0])) * box_impostor_sign(d[2]);
    } else {
        ex = d[0];
        ey = d[2];
    }

    *x = box_clampi((int32_t)floorf((ex + 1.0f) * 0.5f * n + 0.5f), 0, frames - 1);
    *y = box_clampi((int32_t)floorf((ey + 1.0f) * 0.5f * n + 0.5f), 0, frames - 1);
}

/** Add a component to the components the hash reads.
 *
 * @param s The impostor state
 * @param id The component
 */
static void box_impostor_watch(
    box_impostors_t *s,
    ecs_id_t id)
{
    if (!ecs_map_get(&s->watched, id)) {
        box_impostor_watch_t *w = ecs_map_insert_alloc_t(&s->watched, box_impostor_watch_t, id);
        w->resolved = false;
        ecs_vec_init_t(NULL, &w->refs, box_impostor_ref_t, 0);
    }
}

/** Get the entity members of a watched component, found in its reflection on first use.
 *
 * @param world The world
 * @param w The watched component
 * @param id The component
 * @return The entity members
 */
static const ecs_vec_t* box_impostor_watch_refs(
    const ecs_world_t *world,
    box_impostor_watch_t *w,
    ecs_id_t id)
{
    if (!w->resolved) {
        const EcsStruct *st = ecs_get(world, id, EcsStruct);
        int32_t i, count = st ? ecs_vec_count(&st->members) : 0;
        for (i = 0; i < count; i ++) {
            const ecs_member_t *m = ecs_vec_get_t(&st->members, ecs_member_t, i);
            if (m->type == ecs_id(ecs_entity_t)) {
                *ecs_vec_append_t(NULL, &w->refs, box_impostor_ref_t) = (box_impostor_ref_t){
                    .offset = m->offset, .count = glm_imax(m->count, 1)
                };
            }
        }

        w->resolved = true;
    }

    return &w->refs;
}

/** Add the components of a module to the components the hash reads.
 *
 * @param world The world
 * @param s The impostor state
 * @param path Path of the module
 */
static void box_impostor_watch_module(
    ecs_world_t *world,
    box_impostors_t *s,
    const char *path)
{
    ecs_entity_t module = ecs_lookup(world, path);
    if (!module) {
        goto done;
    }

    ecs_iter_t it = ecs_children(world, module);
    while (ecs_children_next(&it)) {
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            const EcsComponent *c = ecs_get(world, e, EcsComponent);
            if (c && c->size > 0 && e != ecs_id(MaterialId) && e != ecs_id(ShapeMesh) &&
                e != ecs_id(ShapeSurface))
            {
                box_impostor_watch(s, e);
            }
        }
    }

done:
    return;
}

/** Mark an impostor, or every impostor, for a new hash of its source.
 *
 * @param world The world
 * @param s The impostor state
 * @param source The entity with Impostor, BOX_IMPOSTOR_SHARED for every impostor
 */
static void box_impostor_mark(
    const ecs_world_t *world,
    box_impostors_t *s,
    uint64_t source)
{
    if (source == BOX_IMPOSTOR_SHARED) {
        s->changed = true;
    } else {
        box_impostor_t *imp = box_impostor_of(world, source);
        if (imp) {
            imp->changed = true;
        }
    }

    s->work = true;
}

/** Mark the impostor of an entity when the hash of a source read it.
 *
 * @param world The world
 * @param s The impostor state
 * @param e The entity
 */
static void box_impostor_mark_member(
    const ecs_world_t *world,
    box_impostors_t *s,
    ecs_entity_t e)
{
    const ecs_map_val_t *v = e ? ecs_map_get(&s->members, e) : NULL;
    if (v) {
        box_impostor_mark(world, s, *v);
    }
}

/** Register an entity the hash of a source reads as a member of its impostor.
 *
 * @param s The impostor state
 * @param imp The impostor
 * @param source The entity with Impostor
 * @param e The entity
 */
static void box_impostor_member_add(
    box_impostors_t *s,
    box_impostor_t *imp,
    ecs_entity_t source,
    ecs_entity_t e)
{
    ecs_map_val_t *v = ecs_map_get(&s->members, e);
    if (!v) {
        ecs_map_insert(&s->members, e, source);
        *ecs_vec_append_t(NULL, &imp->members, ecs_entity_t) = e;
    } else if (*v != source) {
        *v = BOX_IMPOSTOR_SHARED;
    }
}

/** Forget the members the last hash of a source registered. A member that several impostors
 * share stays, so it keeps marking all of them.
 *
 * @param s The impostor state
 * @param imp The impostor
 * @param source The entity with Impostor
 */
static void box_impostor_members_clear(
    box_impostors_t *s,
    box_impostor_t *imp,
    ecs_entity_t source)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&imp->members); i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&imp->members, ecs_entity_t, i);
        const ecs_map_val_t *v = ecs_map_get(&s->members, e);
        if (v && *v == source) {
            ecs_map_remove(&s->members, e);
        }
    }

    ecs_vec_clear(&imp->members);
}

/** Check whether a component is a pose of an entity.
 *
 * @param id The component
 * @return Whether it is Position, Rotation or Scale
 */
static bool box_impostor_is_pose(
    ecs_id_t id)
{
    return id == ecs_id(Position) || id == ecs_id(Rotation) || id == ecs_id(Scale);
}

/** Hash the images of the textures a component refers to by its entity members, such as the
 * maps of PbrTextures: the state and revision of their loads and their size, so that a texture
 * that loads or changes bakes again. The textures become members of the impostor.
 *
 * @param world The world
 * @param s The impostor state
 * @param imp The impostor
 * @param source The entity with Impostor
 * @param refs box_impostor_ref_t, the entity members of the component
 * @param ptr Its value
 * @param h The hash
 * @return The new hash
 */
static uint64_t box_impostor_hash_textures(
    const ecs_world_t *world,
    box_impostors_t *s,
    box_impostor_t *imp,
    ecs_entity_t source,
    const ecs_vec_t *refs,
    const void *ptr,
    uint64_t h)
{
    int32_t i, k, count = ecs_vec_count(refs);
    for (i = 0; i < count; i ++) {
        const box_impostor_ref_t *m = ecs_vec_get_t(refs, box_impostor_ref_t, i);
        for (k = 0; k < m->count; k ++) {
            ecs_entity_t t = ((const ecs_entity_t*)ECS_OFFSET(ptr, m->offset))[k];
            const TextureStatus *status = t && ecs_is_alive(world, t)
                ? ecs_get(world, t, TextureStatus) : NULL;
            const Texture *size = status ? ecs_get(world, t, Texture) : NULL;
            if (t && ecs_is_alive(world, t)) {
                box_impostor_member_add(s, imp, source, t);
            }

            if (status) {
                h = box_hash_bytes(h, &status->state, ECS_SIZEOF(status->state));
                h = box_hash_bytes(h, &status->revision, ECS_SIZEOF(status->revision));
            }

            if (size) {
                h = box_hash_bytes(h, size, ECS_SIZEOF(Texture));
            }
        }
    }

    return h;
}

/** Hash the watched components of an entity and of its prefabs, which become members of the
 * impostor.
 *
 * @param world The world
 * @param s The impostor state
 * @param imp The impostor
 * @param source The entity with Impostor
 * @param e The entity
 * @param h The hash
 * @param root Whether the entity is the root of the source, whose pose the bake leaves out
 * @param depth Prefabs above the entity walked
 * @return The new hash
 */
static uint64_t box_impostor_hash_entity(
    const ecs_world_t *world,
    box_impostors_t *s,
    box_impostor_t *imp,
    ecs_entity_t source,
    ecs_entity_t e,
    uint64_t h,
    bool root,
    int32_t depth)
{
    const ecs_type_t *type = ecs_get_type(world, e);
    int32_t i;
    box_impostor_member_add(s, imp, source, e);
    if (!type) {
        goto done;
    }

    for (i = 0; i < type->count; i ++) {
        ecs_id_t id = type->array[i];
        if (ECS_IS_PAIR(id)) {
            if (ECS_PAIR_FIRST(id) == EcsIsA && depth < BOX_IMPOSTOR_DEPTH_MAX) {
                ecs_entity_t base = ecs_pair_second(world, id);
                h = box_hash_bytes(h, &base, ECS_SIZEOF(base));
                h = box_impostor_hash_entity(world, s, imp, source, base, h, root, depth + 1);
            }

            continue;
        }

        box_impostor_watch_t *w = ecs_map_get_deref(&s->watched, box_impostor_watch_t, id);
        if (!w || (root && box_impostor_is_pose(id))) {
            continue;
        }

        const ecs_type_info_t *ti = ecs_get_type_info(world, id);
        const void *ptr = ecs_get_id(world, e, id);
        h = box_hash_bytes(h, &id, ECS_SIZEOF(id));
        if (ti && ptr) {
            h = box_hash_bytes(h, ptr, ti->size);
            h = box_impostor_hash_textures(world, s, imp, source,
                box_impostor_watch_refs(world, w, id), ptr, h);
        }
    }

done:
    return h;
}

/** Hash an entity and the hierarchy under it.
 *
 * @param world The world
 * @param s The impostor state
 * @param imp The impostor
 * @param source The entity with Impostor
 * @param e The entity
 * @param h The hash
 * @param root Whether the entity is the root of the source
 * @param depth Depth of the entity in the hierarchy
 * @return The new hash
 */
static uint64_t box_impostor_hash_tree(
    const ecs_world_t *world,
    box_impostors_t *s,
    box_impostor_t *imp,
    ecs_entity_t source,
    ecs_entity_t e,
    uint64_t h,
    bool root,
    int32_t depth)
{
    h = box_hash_bytes(h, &e, ECS_SIZEOF(e));
    h = box_impostor_hash_entity(world, s, imp, source, e, h, root, 0);
    if (depth >= BOX_IMPOSTOR_DEPTH_MAX) {
        goto done;
    }

    ecs_iter_t it = ecs_children(world, e);
    while (ecs_children_next(&it)) {
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            h = box_impostor_hash_tree(world, s, imp, source, it.entities[i], h, false,
                depth + 1);
        }
    }

done:
    return h;
}

/** Clone an entity that is not a prefab with the hierarchy under it.
 *
 * @param world The world
 * @param src The entity
 * @param parent Parent of the clone, 0 to keep the one of the entity
 * @param depth Depth of the entity in the hierarchy
 * @return The clone
 */
static ecs_entity_t box_impostor_clone(
    ecs_world_t *world,
    ecs_entity_t src,
    ecs_entity_t parent,
    int32_t depth)
{
    ecs_entity_t result = ecs_clone(world, 0, src, true);
    if (parent) {
        ecs_add_pair(world, result, EcsChildOf, parent);
    }

    if (depth >= BOX_IMPOSTOR_DEPTH_MAX) {
        goto done;
    }

    ecs_iter_t it = ecs_children(world, src);
    while (ecs_children_next(&it)) {
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            box_impostor_clone(world, it.entities[i], result, depth + 1);
        }
    }

done:
    return result;
}

/** Make the scene of an impostor, with the mesh shaders of the scene of its source.
 *
 * The scene draws unlit, so the lighting features are off. Its shaders are those of the source
 * scene without Wind, TextureScroll, Fresnel, the planar reflections and the dithered ranges,
 * and without the transmissive ones, which would make the views differ.
 *
 * Its shapes draw without those features, and no error is logged for them.
 *
 * @param world The world
 * @param source The entity with Impostor
 * @return The Scene root
 */
static ecs_entity_t box_impostor_scene(
    ecs_world_t *world,
    ecs_entity_t source)
{
    int32_t i, count;
    const box_render_variant_t *variants = box_render_variants_of(world,
        box_view_scene_of(world, source), &count);
    ecs_entity_t result = ecs_new_w_id(world, RenderImpostorScene);
    ecs_set(world, result, Scene, {0});
    box_render_variants_impostor_scene(world, result);
    for (i = 0; i < count; i ++) {
        MeshShader m = variants[i].desc;
        if (m.transmission || m.water || m.distortion || m.impostors) {
            continue;
        }

        m.wind = false;
        m.texture_scroll = false;
        m.fresnel = false;
        m.planar_reflection = false;
        m.draw_range = false;
        ecs_set_ptr(world, ecs_new_w_pair(world, EcsChildOf, result), MeshShader, &m);
    }

    return result;
}

/** Make the copy of the hierarchy of an impostor in its scene, at the origin.
 *
 * @param world The world
 * @param source The entity with Impostor
 * @param scene The scene of the impostor
 * @return The root of the copy
 */
static ecs_entity_t box_impostor_copy(
    ecs_world_t *world,
    ecs_entity_t source,
    ecs_entity_t scene)
{
    ecs_entity_t result;
    if (ecs_has_id(world, source, EcsPrefab)) {
        result = ecs_new_w_pair(world, EcsIsA, source);
        ecs_add_pair(world, result, EcsChildOf, scene);
    } else {
        result = box_impostor_clone(world, source, scene, 0);
        ecs_remove(world, result, RenderImpostor);
        ecs_remove(world, result, Impostor);
        ecs_remove(world, result, ImpostorStatus);
    }

    ecs_set(world, result, Position, {0, 0, 0});
    if (ecs_has(world, source, Rotation)) {
        ecs_set(world, result, Rotation, {0, 0, 0});
    }

    if (ecs_has(world, source, Scale)) {
        ecs_set(world, result, Scale, {1, 1, 1});
    }

    return result;
}

/** Add the bounds the spatial index holds for an entity and the hierarchy under it.
 *
 * @param world The world
 * @param e The entity
 * @param min The minimum corner, grown
 * @param max The maximum corner, grown
 * @param depth Depth of the entity in the hierarchy
 * @return Whether an entity of the hierarchy has bounds
 */
static bool box_impostor_bounds(
    const ecs_world_t *world,
    ecs_entity_t e,
    vec3 min,
    vec3 max,
    int32_t depth)
{
    vec3 lo, hi;
    bool result = false;
    if (box_spatial_bounds(world, e, NULL, lo, hi)) {
        glm_vec3_minv(min, lo, min);
        glm_vec3_maxv(max, hi, max);
        result = true;
    }

    if (depth >= BOX_IMPOSTOR_DEPTH_MAX) {
        goto done;
    }

    ecs_iter_t it = ecs_children(world, e);
    while (ecs_children_next(&it)) {
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            result |= box_impostor_bounds(world, it.entities[i], min, max, depth + 1);
        }
    }

done:
    return result;
}

/** Clamp the grid of an Impostor to what the bake supports.
 *
 * @param in The component
 * @param frames Receives the views per axis
 * @param resolution Receives the pixels of a view
 */
static void box_impostor_grid(
    const Impostor *in,
    int32_t *frames,
    int32_t *resolution)
{
    *frames = box_clampi(in->frames, 2, BOX_IMPOSTOR_FRAMES_MAX);
    *resolution = glm_imax(in->resolution, BOX_IMPOSTOR_RESOLUTION_MIN);
    if (*frames * *resolution > BOX_IMPOSTOR_ATLAS_MAX) {
        *resolution = BOX_IMPOSTOR_ATLAS_MAX / *frames;
    }
}

/** Start a bake of an impostor from its first view.
 *
 * @param imp The impostor
 */
static void box_impostor_restart(
    box_impostor_t *imp)
{
    imp->baking = true;
    imp->next = 0;
    imp->status.baking = true;
    imp->status.baked = 0;
    imp->status_dirty = true;
}

/** A member of an impostor changed: a watched component, a texture or its place in a hierarchy
 * was added, set or removed. Its impostor hashes its source again.
 *
 * @param it The iterator of the observer
 */
static void box_impostor_on_member(
    ecs_iter_t *it)
{
    box_impostors_t *s = it->ctx;
    ecs_id_t id = ecs_field_id(it, 0);
    int32_t i;
    if (ecs_is_fini(it->world) || !ecs_map_count(&s->members)) {
        goto done;
    }

    if (ECS_IS_PAIR(id) && ECS_PAIR_FIRST(id) == EcsChildOf) {
        box_impostor_mark_member(it->world, s, ecs_pair_second(it->world, id));
    }

    for (i = 0; i < it->count; i ++) {
        box_impostor_mark_member(it->world, s, it->entities[i]);
    }

done:
    return;
}

/** Observe a component or pair of the members of the impostors.
 *
 * @param world The world
 * @param s The impostor state
 * @param id The component or pair
 */
static void box_impostor_observe_id(
    ecs_world_t *world,
    box_impostors_t *s,
    ecs_id_t id)
{
    ecs_observer(world, {
        .query.terms = {{ .id = id, .src.id = EcsSelf, .inout = EcsInOutNone }},
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = { EcsOnAdd, EcsOnSet, EcsOnRemove },
        .callback = box_impostor_on_member,
        .ctx = s
    });
}

/** Create the observers of the members when the first impostor is made, so a world without
 * impostors has none: one per component the hash reads, of the images of the textures and of
 * the children of the hierarchies.
 *
 * @param world The world
 * @param s The impostor state
 */
static void box_impostor_observe(
    ecs_world_t *world,
    box_impostors_t *s)
{
    ecs_entity_t scope = ecs_set_scope(world, 0);
    ecs_map_iter_t it = ecs_map_iter(&s->watched);
    while (ecs_map_next(&it)) {
        box_impostor_observe_id(world, s, ecs_map_key(&it));
    }

    if (!ecs_map_get(&s->watched, ecs_id(Texture))) {
        box_impostor_observe_id(world, s, ecs_id(Texture));
    }

    if (!ecs_map_get(&s->watched, ecs_id(TextureStatus))) {
        box_impostor_observe_id(world, s, ecs_id(TextureStatus));
    }

    ecs_observer(world, {
        .query.terms = {{ .id = ecs_pair(EcsChildOf, EcsWildcard), .src.id = EcsSelf }},
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = { EcsOnAdd, EcsOnRemove },
        .callback = box_impostor_on_member,
        .ctx = s
    });

    ecs_set_scope(world, scope);
    s->observing = true;
}

/** Follow the changes of an impostor: a source that changed gets a new copy, and a change of
 * the source or of the grid starts a bake.
 *
 * The source is hashed when the impostor is new or a member of it changed, which registers its
 * members again.
 *
 * @param world The world
 * @param s The impostor state
 * @param e The entity with Impostor
 */
static void box_impostor_update(
    ecs_world_t *world,
    box_impostors_t *s,
    ecs_entity_t e)
{
    RenderImpostor *r = ecs_is_alive(world, e) ? ecs_get_mut(world, e, RenderImpostor) : NULL;
    const Impostor *v = r ? ecs_get(world, e, Impostor) : NULL;
    int32_t frames, resolution;
    uint64_t hash;
    if (!r || !v) {
        goto done;
    }

    Impostor value = *v;
    box_impostor_t *imp = r->state;
    if (s->changed && imp) {
        imp->changed = true;
    }

    if (!imp) {
        imp = r->state = ecs_os_calloc_t(box_impostor_t);
        ecs_vec_init_t(NULL, &imp->added, ecs_entity_t, 0);
        ecs_vec_init_t(NULL, &imp->members, ecs_entity_t, 0);
        imp->status_dirty = true;
        imp->dirty = true;
        imp->changed = true;
        imp->distance = -1.0f;
    }

    if (!s->observing) {
        box_impostor_observe(world, s);
    }

    hash = imp->hash;
    if (imp->changed) {
        imp->changed = false;
        box_impostor_members_clear(s, imp, e);
        hash = box_impostor_hash_tree(world, s, imp, e, e, BOX_HASH_SEED, true, 0);
    }

    if (!imp->scene || !ecs_is_alive(world, imp->scene)) {
        imp->scene = box_impostor_scene(world, e);
        imp->copy = 0;
    }

    if (!imp->copy || !ecs_is_alive(world, imp->copy) || hash != imp->hash || imp->rebake) {
        if (imp->copy && ecs_is_alive(world, imp->copy)) {
            ecs_delete(world, imp->copy);
        }

        imp->copy = box_impostor_copy(world, e, imp->scene);
        imp->hash = hash;
        imp->rebake = false;
        imp->settle = BOX_IMPOSTOR_SETTLE;
        box_impostor_restart(imp);
    }

    box_impostor_grid(&value, &frames, &resolution);
    if (frames != imp->frames || resolution != imp->resolution ||
        value.hemisphere != imp->hemisphere)
    {
        imp->frames = frames;
        imp->resolution = resolution;
        imp->hemisphere = value.hemisphere;
        box_impostor_restart(imp);
    }

done:
    return;
}

/** Get a new atlas handle.
 *
 * @param s The impostor state
 * @return The handle
 */
static uint32_t box_impostor_texture(
    box_impostors_t *s)
{
    uint32_t result = BOX_RENDER_IMPOSTOR_TEXTURE_FIRST + s->next_texture;
    s->next_texture = (s->next_texture + 1) % (0x80000000u - BOX_RENDER_IMPOSTOR_TEXTURE_FIRST);

    return result;
}

/** Add one view of the bake of an impostor to the packet: a view and a target per channel and
 * the copies of the targets into the atlases.
 *
 * @param world The world
 * @param s The impostor state
 * @param imp The impostor
 * @param p The packet
 * @param index Index of the view, row by row
 */
static void box_impostor_send(
    ecs_world_t *world,
    box_impostors_t *s,
    box_impostor_t *imp,
    box_render_packet_t *p,
    int32_t index)
{
    int32_t res = imp->resolution, frames = imp->frames;
    int32_t x = index % frames, y = index / frames;
    int32_t pad = glm_imax(res / 16, 1);
    vec3 dir, center, eye, up = {0.0f, 1.0f, 0.0f};
    mat4 view_matrix;
    float radius = glm_max(glm_vec3_distance(imp->min, imp->max) * 0.5f, 1e-3f);
    uint32_t c;
    box_impostor_frame_direction(frames, imp->hemisphere, x, y, dir);
    glm_vec3_center(imp->min, imp->max, center);
    glm_vec3_scale(dir, 2.0f * radius, eye);
    glm_vec3_add(center, eye, eye);
    if (fabsf(dir[1]) > 0.999f) {
        glm_vec3_copy((vec3){0.0f, 0.0f, -1.0f}, up);
    }

    glm_lookat(eye, center, up, view_matrix);
    Camera camera = {
        .fov = 60.0f,
        .near_ = radius,
        .far_ = 3.0f * radius,
        .aspect_ratio = 1.0f,
        .ortho = true,
        .ortho_height = 2.0f * radius * (float)res / (float)(res - 2 * pad)
    };

    for (c = 0; c < BOX_RENDER_IMPOSTOR_CHANNELS; c ++) {
        uint32_t handle = BOX_RENDER_IMPOSTOR_TARGET_FIRST + s->next_target;
        s->next_target = (s->next_target + 1) % BOX_IMPOSTOR_TARGETS;
        box_render_target_desc_t *desc = box_render_packet_resource(p, BOX_RENDER_TARGET,
            BOX_RENDER_CREATE, handle, sizeof(box_render_target_desc_t));
        ecs_os_memset_t(desc, 0, box_render_target_desc_t);
        desc->width = desc->render_width = res;
        desc->height = desc->render_height = res;

        box_render_view_t v;
        box_render_view_init(world, &v, 0, NULL, imp->scene);
        v.camera_data = camera;
        v.cull.bounds = true;
        v.cull.min_dimension = 0;
        glm_mat4_copy(view_matrix, v.view_matrix);
        glm_mat4_inv(view_matrix, v.camera_transform);
        box_render_view_frustum(&v);
        v.target = handle;
        v.impostor = c + 1;
        *box_render_packet_append_t(p, views, box_render_view_t) = v;
        box_render_packet_view_use(p, &v);

        box_render_target_t *target = box_render_packet_target(p, handle, NULL);
        target->exclusive = true;
        ecs_os_memcpy_n(target->clear, box_impostor_clear[c], float, 4);

        box_render_impostor_blit_t *blit = ecs_vec_append_t(
            NULL, &p->impostor_blits, box_render_impostor_blit_t);
        box_render_packet_use(p, BOX_RENDER_SHADER_IMPOSTOR);
        blit->target = handle;
        blit->atlas = imp->back[c];
        blit->channel = c + 1;
        blit->atlas_size = (uint32_t)(frames * res);
        blit->x = (uint32_t)(x * res);
        blit->y = (uint32_t)(y * res);
        blit->dilate = (uint32_t)box_clampi(res / 8, 2, 16);
        blit->last = index == frames * frames - 1;
        *ecs_vec_append_t(NULL, &s->sent, uint32_t) = handle;
    }
}

/** Finish the bake of an impostor: its atlases become the front ones and its status ready.
 *
 * @param world The world
 * @param s The impostor state
 * @param imp The impostor
 */
static void box_impostor_finish(
    ecs_world_t *world,
    box_impostors_t *s,
    box_impostor_t *imp)
{
    int32_t c;
    (void)world;
    for (c = 0; c < BOX_RENDER_IMPOSTOR_CHANNELS; c ++) {
        if (imp->front[c]) {
            *ecs_vec_append_t(NULL, &s->released, uint32_t) = imp->front[c];
        }

        imp->front[c] = imp->back[c];
        imp->back[c] = 0;
    }

    imp->baking = false;
    imp->status.ready = true;
    imp->status.baking = false;
    imp->status.revision ++;
    imp->status.frames = imp->frames;
    imp->status.resolution = imp->resolution;
    imp->status.atlas_size = imp->frames * imp->resolution;
    imp->status.hemisphere = imp->hemisphere;
    imp->status.bake_time = (float)ecs_time_measure(&imp->started);
    glm_vec3_center(imp->min, imp->max, imp->status.center);
    glm_vec3_sub(imp->max, imp->min, imp->extent);
    glm_vec3_scale(imp->extent, 0.5f, imp->extent);
    imp->status.radius = glm_max(glm_vec3_distance(imp->min, imp->max) * 0.5f, 1e-3f);
    imp->status_dirty = true;
}

/** Send the next views of an impostor that bakes, as many as the budget has left.
 *
 * @param world The world
 * @param s The impostor state
 * @param imp The impostor
 * @param p The packet
 * @param budget Views the frame may still send, lowered by the views sent
 */
static void box_impostor_bake(
    ecs_world_t *world,
    box_impostors_t *s,
    box_impostor_t *imp,
    box_render_packet_t *p,
    int32_t *budget)
{
    vec3 min = {FLT_MAX, FLT_MAX, FLT_MAX}, max = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
    int32_t c, views = imp->frames * imp->frames;
    if (imp->settle > 0) {
        imp->settle --;
        goto done;
    }

    if (!*budget && imp->next < views) {
        goto done;
    }

    if (!imp->copy || !box_impostor_bounds(world, imp->copy, min, max, 0)) {
        goto done;
    }

    if (imp->next && (!glm_vec3_eqv_eps(min, imp->min) || !glm_vec3_eqv_eps(max, imp->max))) {
        box_impostor_restart(imp);
    }

    if (!imp->next) {
        imp->first_frame = p->frame;
        glm_vec3_copy(min, imp->min);
        glm_vec3_copy(max, imp->max);
        ecs_os_get_time(&imp->started);
        for (c = 0; c < BOX_RENDER_IMPOSTOR_CHANNELS; c ++) {
            if (!imp->back[c]) {
                imp->back[c] = box_impostor_texture(s);
            }
        }
    }

    while (*budget > 0 && imp->next < views) {
        box_impostor_send(world, s, imp, p, imp->next);
        imp->last_frame = p->frame;
        imp->next ++;
        (*budget) --;
    }

    imp->status.baked = imp->next;
    imp->status_dirty = true;

done:
    return;
}

/** Get the half size of the card of a bake: the radius of the sphere the views frame, widened
 * by the margin the views leave around it, as box_impostor_send frames them.
 *
 * @param status The status of the bake
 * @return The half size
 */
static float box_impostor_card_half(
    const ImpostorStatus *status)
{
    int32_t res = glm_imax(status->resolution, BOX_IMPOSTOR_RESOLUTION_MIN);
    int32_t pad = glm_imax(res / 16, 1);

    return status->radius * (float)res / (float)(res - 2 * pad);
}

/** Give the card prefab of an impostor the mesh of its last bake.
 *
 * Two triangles whose UVs are the corners of the card and whose per vertex data holds the grid
 * (impostor_grid of impostor_card.wgsl), which the shaders place the corners by.
 *
 * Their positions are corners of the box of the bake, the bounds that the cull pass tests, from
 * which the shaders fit the card to the box as seen along the view (impostor_corner).
 *
 * @param world The world
 * @param imp The impostor
 */
static void box_impostor_card_mesh(
    ecs_world_t *world,
    box_impostor_t *imp)
{
    static const float corners[4][2] = { {0, 0}, {1, 0}, {0, 1}, {1, 1} };
    static const float signs[4][3] = { {-1, -1, -1}, {1, -1, 1}, {-1, 1, -1}, {1, 1, 1} };
    static const uint32_t indices[6] = { 0, 1, 2, 2, 1, 3 };
    const ImpostorStatus *st = &imp->status;
    float half = box_impostor_card_half(st);
    Mesh3 m = {0};
    int32_t i;
    ecs_vec_init_t(NULL, &m.vertices, vec3, 4);
    ecs_vec_init_t(NULL, &m.normals, vec3, 4);
    ecs_vec_init_t(NULL, &m.uvs, vec2, 4);
    ecs_vec_init_t(NULL, &m.data0, vec4, 4);
    ecs_vec_init_t(NULL, &m.data1, vec4, 4);
    ecs_vec_init_t(NULL, &m.indices, uint32_t, 6);
    for (i = 0; i < 4; i ++) {
        float *p = *ecs_vec_append_t(NULL, &m.vertices, vec3);
        p[0] = st->center[0] + signs[i][0] * imp->extent[0];
        p[1] = st->center[1] + signs[i][1] * imp->extent[1];
        p[2] = st->center[2] + signs[i][2] * imp->extent[2];
        glm_vec3_copy((vec3){0.0f, 0.0f, 1.0f}, *ecs_vec_append_t(NULL, &m.normals, vec3));
        float *uv = *ecs_vec_append_t(NULL, &m.uvs, vec2);
        uv[0] = corners[i][0];
        uv[1] = corners[i][1];
        glm_vec4_copy((vec4){(float)st->frames, st->hemisphere ? 1.0f : 0.0f,
            st->radius / half, half}, *ecs_vec_append_t(NULL, &m.data0, vec4));
        glm_vec4_copy((vec4){st->center[0], st->center[1], st->center[2], 0.0f},
            *ecs_vec_append_t(NULL, &m.data1, vec4));
    }

    ecs_os_memcpy(ecs_vec_grow_t(NULL, &m.indices, uint32_t, 6), indices, ECS_SIZEOF(indices));
    ecs_set_ptr(world, imp->card, Mesh3, &m);
    ecs_vec_fini_t(NULL, &m.vertices, vec3);
    ecs_vec_fini_t(NULL, &m.normals, vec3);
    ecs_vec_fini_t(NULL, &m.uvs, vec2);
    ecs_vec_fini_t(NULL, &m.data0, vec4);
    ecs_vec_fini_t(NULL, &m.data1, vec4);
    ecs_vec_fini_t(NULL, &m.indices, uint32_t);
}

/** Make the prefab of the cards of an impostor in its scene, which holds their mesh and
 * material; the cards themselves are slots of the draws.
 *
 * @param world The world
 * @param imp The impostor
 */
static void box_impostor_card_prefab(
    ecs_world_t *world,
    box_impostor_t *imp)
{
    imp->card = ecs_new_w_id(world, EcsPrefab);
    ecs_add_pair(world, imp->card, EcsChildOf, imp->scene);
    ecs_set(world, imp->card, PbrMaterial, {.metallic = 0, .roughness = BOX_IMPOSTOR_ROUGHNESS});
    imp->card_revision = 0;
    imp->distance = -1.0f;
    imp->dirty = true;
}

/** Check whether an instance is a prefab or lives in the scene of an impostor, such as the copy
 * a bake renders, which get no card.
 *
 * @param world The world
 * @param inst The instance
 * @return Whether it gets no card
 */
static bool box_impostor_skipped(
    const ecs_world_t *world,
    ecs_entity_t inst)
{
    bool result = ecs_has_id(world, inst, EcsPrefab);
    ecs_entity_t cur = inst;
    int32_t depth = 0;
    while (!result && cur && depth < BOX_IMPOSTOR_DEPTH_MAX) {
        result = ecs_has_id(world, cur, RenderImpostorScene);
        cur = ecs_get_parent(world, cur);
        depth ++;
    }

    return result;
}

/** Give the instances of the prefab of an impostor that have none a card, and remove the cards
 * of the instances that are gone.
 *
 * @param world The world
 * @param d The draw state
 * @param imp The impostor
 * @param e The entity with Impostor
 */
static void box_impostor_cards_scan(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_impostor_t *imp,
    ecs_entity_t e)
{
    int32_t i, kept = 0;
    ecs_iter_t it = ecs_each_id(world, ecs_pair(EcsIsA, e));
    while (ecs_each_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t inst = it.entities[i];
            if (box_draws_card(d, inst)) {
                kept ++;
            } else if (!box_impostor_skipped(world, inst)) {
                box_draws_card_add(d, e, inst);
                kept ++;
            }
        }
    }

    if (box_draws_impostor_cards(d, e) > kept) {
        box_draws_cards_prune(world, d, e);
    }

    ecs_vec_clear(&imp->added);
    imp->dirty = false;
}

/** Give the instances that the prefab of an impostor gained since the last extract a card.
 *
 * @param world The world
 * @param d The draw state
 * @param imp The impostor
 * @param e The entity with Impostor
 */
static void box_impostor_cards_added(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_impostor_t *imp,
    ecs_entity_t e)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&imp->added); i ++) {
        ecs_entity_t inst = *ecs_vec_get_t(&imp->added, ecs_entity_t, i);
        if (ecs_is_alive(world, inst) && ecs_has_pair(world, inst, EcsIsA, e) &&
            !box_impostor_skipped(world, inst))
        {
            box_draws_card_add(d, e, inst);
        }
    }

    ecs_vec_clear(&imp->added);
}

/** Follow the instances of an impostor with cards while it has a ready bake and a distance, and
 * remove them otherwise, so the instances draw their whole hierarchy until the bake is ready.
 *
 * @param world The world
 * @param d The draw state
 * @param imp The impostor
 * @param e The entity with Impostor
 */
static void box_impostor_cards(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_impostor_t *imp,
    ecs_entity_t e)
{
    const Impostor *value = ecs_get(world, e, Impostor);
    float distance = value && isfinite(value->distance) ? value->distance : 0.0f;
    float fade = value && isfinite(value->fade) ? glm_max(value->fade, 0.0f) : 0.0f;
    if (!imp->status.ready || !imp->front[ImpostorAlbedo] || distance <= 0.0f) {
        if (imp->distance >= 0.0f) {
            box_draws_impostor(world, d, e, 0, 0.0f, 0.0f, 0.0f);
            imp->distance = -1.0f;
        }

        ecs_vec_clear(&imp->added);
        imp->dirty = true;
        goto done;
    }

    if (!imp->card || !ecs_is_alive(world, imp->card)) {
        box_draws_impostor(world, d, e, 0, 0.0f, 0.0f, 0.0f);
        box_impostor_card_prefab(world, imp);
    }

    if (imp->card_revision != imp->status.revision) {
        box_impostor_card_mesh(world, imp);
        imp->card_revision = imp->status.revision;
    }

    float height = isfinite(value->view_height) ? glm_max(value->view_height, 0.0f) : 0.0f;
    if (distance != imp->distance || fade != imp->fade || height != imp->view_height) {
        imp->view_height = height;
        imp->distance = distance;
        imp->fade = fade;
        box_draws_impostor(world, d, e, imp->card, distance, fade, height);
    }

    if (imp->dirty) {
        box_impostor_cards_scan(world, d, imp, e);
    } else if (ecs_vec_count(&imp->added)) {
        box_impostor_cards_added(world, d, imp, e);
    }

done:
    return;
}

/** Destroy the targets of the previous views and the released atlases, follow the changes of
 * the impostors and send the views of their bakes within the budget.
 *
 * The system is immediate, so the scenes and copies it makes exist at once and the status it
 * sets is visible in the same frame. It returns at once while no impostor, member or instance
 * changed, none bakes, nothing waits for the next packet and the backend is the same.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractImpostors(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_impostors_t *s = box_impostors_get(world);
    box_render_draws_t *d = NULL;
    const ImpostorBudget *b = ecs_singleton_get(world, ImpostorBudget);
    int32_t i, budget = b ? glm_imax(b->frames, 1) : BOX_IMPOSTOR_BUDGET;
    box_render_packet_t *p = NULL;
    bool any = false;
    ecs_iter_t qit;
    if (!s->work && box_render_get_backend(world)->generation == s->generation) {
        goto done;
    }

    s->work = false;
    ecs_vec_clear(&s->entities);
    qit = ecs_query_iter(world, s->query);
    while (ecs_query_next(&qit)) {
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &s->entities, ecs_entity_t, qit.count),
            qit.entities, ecs_entity_t, qit.count);
    }

    for (i = 0; i < ecs_vec_count(&s->entities); i ++) {
        box_impostor_update(world, s, *ecs_vec_get_t(&s->entities, ecs_entity_t, i));
        any = true;
    }

    s->changed = false;

    if (!any && !ecs_vec_count(&s->sent) && !ecs_vec_count(&s->released) &&
        !ecs_vec_count(&s->reads))
    {
        s->generation = box_render_get_backend(world)->generation;
        goto done;
    }

    p = box_render_packet(world);
    if (p->generation != s->generation) {
        s->generation = p->generation;
        ecs_vec_clear(&s->sent);
        ecs_vec_clear(&s->released);
        for (i = 0; i < ecs_vec_count(&s->entities); i ++) {
            box_impostor_t *imp = box_impostor_of(
                world, *ecs_vec_get_t(&s->entities, ecs_entity_t, i));
            if (imp) {
                ecs_os_memset_n(imp->front, 0, uint32_t, BOX_RENDER_IMPOSTOR_CHANNELS);
                imp->status.ready = false;
                box_impostor_restart(imp);
            }
        }
    }

    for (i = 0; i < ecs_vec_count(&s->sent); i ++) {
        uint32_t handle = *ecs_vec_get_t(&s->sent, uint32_t, i);
        box_render_packet_resource(p, BOX_RENDER_TARGET, BOX_RENDER_DESTROY, handle, 0);
    }

    for (i = 0; i < ecs_vec_count(&s->released); i ++) {
        uint32_t handle = *ecs_vec_get_t(&s->released, uint32_t, i);
        box_render_packet_resource(p, BOX_RENDER_TEXTURE, BOX_RENDER_DESTROY, handle, 0);
    }

    ecs_vec_clear(&s->sent);
    ecs_vec_clear(&s->released);
    for (i = 0; i < ecs_vec_count(&s->reads); i ++) {
        box_impostor_read_t *r = ecs_vec_get_t(&s->reads, box_impostor_read_t, i);
        uint32_t size = (uint32_t)ecs_os_strlen(r->path) + 1, offset = 0;
        char *path = box_render_packet_reserve(p, size, &offset);
        ecs_os_memcpy(path, r->path, (ecs_size_t)size);
        box_render_impostor_read_t *read = ecs_vec_append_t(
            NULL, &p->impostor_reads, box_render_impostor_read_t);
        read->atlas = r->atlas;
        read->path = offset;
        ecs_os_free(r->path);
    }

    ecs_vec_clear(&s->reads);
    d = box_draws_state(world);
    box_render_gpu_stats_t stats;
    bool gpu = box_render_gpu_stats(world, &stats);
    if (gpu && stats.count.pipelines_building) {
        budget = 0;
    }

    for (i = 0; i < ecs_vec_count(&s->entities); i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&s->entities, ecs_entity_t, i);
        box_impostor_t *imp = box_impostor_of(world, e);
        if (!imp) {
            continue;
        }

        if (imp->baking) {
            if (gpu && imp->next && stats.gauge.impostor_retry >= imp->first_frame) {
                box_impostor_restart(imp);
            }

            box_impostor_bake(world, s, imp, p, &budget);
            if (imp->next == imp->frames * imp->frames &&
                (!gpu || stats.gauge.impostor_frame >= imp->last_frame))
            {
                box_impostor_finish(world, s, imp);
            }
        }

        if (imp->status_dirty) {
            imp->status_dirty = false;
            ecs_set_ptr(world, e, ImpostorStatus, &imp->status);
        }

        box_impostor_cards(world, d, imp, e);
        s->work |= imp->baking || imp->changed || imp->rebake;
    }

    s->work |= ecs_vec_count(&s->sent) || ecs_vec_count(&s->released);

done:
    return;
}

/** Queue the instances that the prefab of an impostor gained for a card in the next extract. An
 * instance that stops being one, or is deleted, loses its card at once.
 *
 * @param it The iterator of the observer
 */
static void box_impostor_on_instance(
    ecs_iter_t *it)
{
    box_impostors_t *s = box_impostors_get(it->world);
    ecs_id_t id = ecs_field_id(it, 0);
    box_impostor_t *imp = NULL;
    int32_t i;
    if (!s || ecs_is_fini(it->world) || !ECS_IS_PAIR(id)) {
        goto done;
    }

    imp = box_impostor_of(it->world, ecs_pair_second(it->world, id));
    if (imp) {
        s->work = true;
    }

    for (i = 0; i < it->count; i ++) {
        box_impostor_mark_member(it->world, s, it->entities[i]);
    }

    if (imp && it->event == EcsOnRemove) {
        box_render_draws_t *d = box_draws_state(it->world);
        for (i = 0; i < it->count; i ++) {
            box_draws_card_remove(it->world, d, it->entities[i]);
        }
    } else if (imp && !imp->dirty) {
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &imp->added, ecs_entity_t, it->count),
            it->entities, ecs_entity_t, it->count);
    }

done:
    return;
}

/** An Impostor was added or set: the system follows it in the next extract. A hook, so that it
 * also runs for prefabs.
 *
 * @param it The iterator of the hook
 */
static void box_impostor_on_set(
    ecs_iter_t *it)
{
    box_impostors_t *s = box_impostors_get(it->world);
    if (s) {
        s->work = true;
    }
}

/** Remove the record of the entities that lose their Impostor, prefabs and disabled entities
 * included, which frees their bake.
 *
 * @param it The iterator of the observer
 */
static void box_impostor_unset(
    ecs_iter_t *it)
{
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        ecs_remove(it->stage, it->entities[i], RenderImpostor);
    }
}

/** Free the bake of an impostor whose record is removed, with its scene and copy, and queue its
 * atlases for release.
 *
 * @param it The iterator of the hook
 */
static void box_impostor_record_on_remove(
    ecs_iter_t *it)
{
    RenderImpostor *r = ecs_field(it, RenderImpostor, 0);
    box_impostors_t *s = box_impostors_get(it->world);
    int32_t i;
    if (!s || ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        box_impostor_t *imp = r[i].state;
        if (!imp) {
            continue;
        }

        r[i].state = NULL;
        box_draws_impostor(it->world, box_draws_state(it->world), it->entities[i], 0, 0.0f,
            0.0f, 0.0f);
        if (imp->scene && ecs_is_alive(it->world, imp->scene)) {
            ecs_delete(it->world, imp->scene);
        }

        box_impostor_members_clear(s, imp, it->entities[i]);
        box_impostor_release(s, imp);
        box_impostor_free(imp);
        s->work = true;
    }

done:
    return;
}

/** Free the bakes of records destroyed without their on_remove hook, as when the world is
 * deleted.
 *
 * @param ptr The records
 * @param count Number of records
 * @param ti Type info
 */
static void box_impostor_record_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    RenderImpostor *r = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        if (r[i].state) {
            box_impostor_free(r[i].state);
        }
    }
}

/** Give the copy of an impostor record no bake, as the bake belongs to the entity it was copied
 * from.
 *
 * @param dst_ptr The destination values
 * @param src_ptr The source values
 * @param count Number of values
 * @param ti Type info
 */
static void box_impostor_record_copy(
    void *dst_ptr,
    const void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)src_ptr;
    (void)ti;
    ecs_os_memset(dst_ptr, 0, count * ECS_SIZEOF(RenderImpostor));
}

void box_impostor_rebake(
    ecs_world_t *world,
    ecs_entity_t impostor)
{
    box_impostors_t *s = box_impostors_get(world);
    box_impostor_t *imp = s ? box_impostor_of(world, impostor) : NULL;
    if (imp) {
        imp->rebake = true;
        s->work = true;
    }
}

int box_impostor_write(
    ecs_world_t *world,
    ecs_entity_t impostor,
    ImpostorChannel channel,
    const char *path)
{
    box_impostors_t *s = box_impostors_get(world);
    box_impostor_t *imp = s ? box_impostor_of(world, impostor) : NULL;
    int result = -1;
    if (!imp || !imp->status.ready || !path || !path[0] ||
        (uint32_t)channel >= BOX_RENDER_IMPOSTOR_CHANNELS || !imp->front[channel])
    {
        goto done;
    }

    box_impostor_read_t *r = ecs_vec_append_t(NULL, &s->reads, box_impostor_read_t);
    r->atlas = imp->front[channel];
    r->path = ecs_os_strdup(path);
    s->work = true;
    result = 0;
done:
    return result;
}

uint32_t box_render_impostor_atlas(
    const ecs_world_t *world,
    ecs_entity_t impostor,
    ImpostorChannel channel)
{
    box_impostors_t *s = box_impostors_get(world);
    box_impostor_t *imp = s ? box_impostor_of(world, impostor) : NULL;

    return imp && (uint32_t)channel < BOX_RENDER_IMPOSTOR_CHANNELS ? imp->front[channel] : 0;
}

void box_render_impostors_init(
    ecs_world_t *world)
{
    ecs_set_name_prefix(world, "Render");
    ECS_COMPONENT_DEFINE(world, RenderImpostors);
    ecs_set_name_prefix(world, NULL);
    box_state_hooks(world, RenderImpostors, box_render_impostors_free);

    box_types_default(world, Impostor, {
        .frames = 8,
        .resolution = 128,
        .hemisphere = true,
        .distance = 100.0f,
        .fade = 10.0f
    });
    ecs_set_hooks(world, Impostor, {
        .on_add = box_impostor_on_set,
        .on_set = box_impostor_on_set
    });
    box_types_default(world, ImpostorBudget, {
        .frames = BOX_IMPOSTOR_BUDGET
    });
    ecs_add_pair(world, ecs_id(Impostor), EcsOnInstantiate, EcsDontInherit);
    ecs_add_pair(world, ecs_id(ImpostorStatus), EcsOnInstantiate, EcsDontInherit);
    ecs_add_pair(world, ecs_id(Impostor), EcsWith, ecs_id(ImpostorStatus));
    ECS_COMPONENT_DEFINE(world, RenderImpostor);
    ecs_set_hooks(world, RenderImpostor, {
        .ctor = flecs_default_ctor,
        .dtor = box_impostor_record_dtor,
        .copy = box_impostor_record_copy,
        .on_remove = box_impostor_record_on_remove
    });
    ecs_add_pair(world, ecs_id(RenderImpostor), EcsOnInstantiate, EcsDontInherit);
    ecs_add_pair(world, ecs_id(Impostor), EcsWith, ecs_id(RenderImpostor));
    ECS_TAG_DEFINE(world, RenderImpostorScene);

    box_impostors_t *s = ecs_os_calloc_t(box_impostors_t);
    ecs_map_init(&s->watched, NULL);
    ecs_map_init(&s->members, NULL);
    s->work = true;
    ecs_vec_init_t(NULL, &s->sent, uint32_t, 0);
    ecs_vec_init_t(NULL, &s->released, uint32_t, 0);
    ecs_vec_init_t(NULL, &s->reads, box_impostor_read_t, 0);
    ecs_vec_init_t(NULL, &s->entities, ecs_entity_t, 0);
    box_impostor_watch_module(world, s, "box.geometry");
    box_impostor_watch_module(world, s, "box.material");
    box_impostor_watch(s, ecs_id(Position));
    box_impostor_watch(s, ecs_id(Rotation));
    box_impostor_watch(s, ecs_id(Scale));
    box_impostor_watch(s, ecs_id(DrawRange));
    s->query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "ImpostorQuery" }),
        .terms = {
            { .id = ecs_id(Impostor), .inout = EcsIn },
            { .id = ecs_id(RenderImpostor), .inout = EcsIn },
            { .id = EcsPrefab, .oper = EcsOptional }
        }
    });
    ecs_singleton_set(world, RenderImpostors, { .impostors = s });

    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(Impostor) }},
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = { EcsOnRemove },
        .callback = box_impostor_unset
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "ImpostorInstances" }),
        .query.terms = {{ .id = ecs_pair(EcsIsA, EcsWildcard), .src.id = EcsSelf }},
        .query.flags = EcsQueryMatchDisabled,
        .events = { EcsOnAdd, EcsOnRemove },
        .callback = box_impostor_on_instance
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.Impostors" }),
        .phase = RenderExtract,
        .run = BoxRenderExtractImpostors,
        .immediate = true
    });
}
