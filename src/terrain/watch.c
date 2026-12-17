/**
 * @file terrain/watch.c
 * @brief Watches of the entities the structures derived from the world read: the terrain
 * modifiers and areas and the pcg areas. Observers raise the revision of a watch when a watched
 * entity or a component of a watched kind changes, so a frame without such a change derives
 * nothing.
 */

#include "query.h"

/** The watches of a world */
typedef struct box_terrain_watches_t {
    ecs_vec_t list;         /**< box_terrain_watch_t*, the live watches */
    ecs_map_t kinds;        /**< Component of a kind to its observer */
    ecs_map_t values;       /**< Component followed on the watched entities to its observer */
    ecs_entity_t module;    /**< The box.terrain module, parent of the observers */
    ecs_entity_t any[4];    /**< Observers of every component and pair and of the hierarchy,
                             *   made for the first watch that follows every change of its
                             *   entities */
    bool followed;          /**< The observers of the components of the entities are made */
} box_terrain_watches_t;

/** Singleton that owns the watches of a world */
typedef struct TerrainWatches {
    box_terrain_watches_t *state; /**< The watches */
} TerrainWatches;

static ECS_COMPONENT_DECLARE(TerrainWatches);

/** Free the watches of a world, which the structures that own them finish without it.
 *
 * @param ptr The watches
 */
static void box_terrain_watches_free(
    void *ptr)
{
    box_terrain_watches_t *s = ptr;
    ecs_vec_fini_t(NULL, &s->list, box_terrain_watch_t*);
    ecs_map_fini(&s->kinds);
    ecs_map_fini(&s->values);
    ecs_os_free(s);
}

/** Get the watches of a world.
 *
 * @param world The world
 * @return The watches, NULL without box.terrain or while the world is deleted
 */
static box_terrain_watches_t* box_terrain_watches(
    const ecs_world_t *world)
{
    return ecs_id(TerrainWatches) && !box_types_fini(world)
        ? box_state(world, TerrainWatches) : NULL;
}

/** Raise the watches that watch the entities of an observer event.
 *
 * @param it The iterator of the observer
 */
static void BoxTerrainWatchOnEntity(
    ecs_iter_t *it)
{
    box_terrain_watches_t *s = it->ctx;
    box_terrain_watch_t **list = ecs_vec_first(&s->list);
    int32_t i, k, count = box_types_fini(it->world) ? 0 : ecs_vec_count(&s->list);
    for (k = 0; k < count; k ++) {
        box_terrain_watch_t *w = list[k];
        for (i = 0; i < it->count; i ++) {
            if (ecs_map_get(&w->entities, it->entities[i])) {
                w->revision ++;
                break;
            }
        }
    }
}

/** Get the parent an observer event of the hierarchy gives an entity.
 *
 * @param it The iterator of the observer
 * @param i Index of the entity
 * @return The parent, 0 when the event is not of the hierarchy
 */
static ecs_entity_t box_terrain_watch_parent(
    const ecs_iter_t *it,
    int32_t i)
{
    ecs_entity_t result = 0;
    if (ECS_IS_PAIR(it->event_id) && ECS_PAIR_FIRST(it->event_id) == EcsChildOf) {
        result = ecs_pair_second(it->world, it->event_id);
    } else if (it->event_id == ecs_id(EcsParent)) {
        const EcsParent *p = ecs_get(it->world, it->entities[i], EcsParent);
        result = p ? p->value : 0;
    }

    return result;
}

/** Raise the watches that follow every change of their entities: a change of a component of a
 * watched entity, or a child added to or removed from one.
 *
 * @param it The iterator of the observer
 */
static void BoxTerrainWatchOnAny(
    ecs_iter_t *it)
{
    box_terrain_watches_t *s = it->ctx;
    box_terrain_watch_t **list = ecs_vec_first(&s->list);
    int32_t i, k, count = box_types_fini(it->world) ? 0 : ecs_vec_count(&s->list);
    for (k = 0; k < count; k ++) {
        box_terrain_watch_t *w = list[k];
        for (i = 0; w->any && i < it->count; i ++) {
            ecs_entity_t parent = box_terrain_watch_parent(it, i);
            if (ecs_map_get(&w->entities, it->entities[i]) ||
                (parent && ecs_map_get(&w->entities, parent)))
            {
                w->revision ++;
                break;
            }
        }
    }
}

/** Raise the watches of the kind of an observer event.
 *
 * @param it The iterator of the observer
 */
static void BoxTerrainWatchOnKind(
    ecs_iter_t *it)
{
    box_terrain_watches_t *s = it->ctx;
    box_terrain_watch_t **list = ecs_vec_first(&s->list);
    ecs_id_t id = it->event_id;
    int32_t i, k, count = box_types_fini(it->world) ? 0 : ecs_vec_count(&s->list);
    for (k = 0; k < count; k ++) {
        const ecs_id_t *kinds = ecs_vec_first(&list[k]->kinds);
        for (i = 0; i < ecs_vec_count(&list[k]->kinds); i ++) {
            if (kinds[i] == id) {
                list[k]->revision ++;
                break;
            }
        }
    }
}

/** Register the observers of the components every watch follows on its entities, once the
 * modules that define them are imported.
 *
 * @param world The world
 * @param s The watches
 */
static void box_terrain_watch_values(
    ecs_world_t *world,
    box_terrain_watches_t *s)
{
    ecs_id_t values[] = {
        ecs_id(Position), ecs_id(Rotation), ecs_id(Scale), ecs_id(Path2D), ecs_id(Path3D),
        ecs_id(PathPoints), ecs_id(TerrainPathScale), ecs_id(Ellipse), ecs_id(Rectangle),
        ecs_pair(ecs_id(EcsIdentifier), EcsName),
        ecs_id(EcsParent), ecs_id(TextureStatus), ecs_id(TextureGraph), ecs_id(TexturePath),
        ecs_id(TextureGen), ecs_id(TexturePixels)
    };
    ecs_id_t tags[] = {
        ecs_pair(EcsChildOf, EcsWildcard), EcsDisabled, DynamicTransform
    };
    int32_t i;
    for (i = 0; i < (int32_t)(sizeof(values) / sizeof(values[0])); i ++) {
        box_terrain_watch_value(world, values[i]);
    }

    for (i = 0; i < (int32_t)(sizeof(tags) / sizeof(tags[0])); i ++) {
        box_terrain_watch_value(world, tags[i]);
    }

    s->followed = true;
}

void box_terrain_watch_init(
    ecs_world_t *world,
    box_terrain_watch_t *w)
{
    box_terrain_watches_t *s = box_terrain_watches(world);
    ecs_os_memset_t(w, 0, box_terrain_watch_t);
    ecs_map_init(&w->entities, NULL);
    ecs_vec_init_t(NULL, &w->kinds, ecs_id_t, 0);
    w->revision = 1;
    if (s) {
        *ecs_vec_append_t(NULL, &s->list, box_terrain_watch_t*) = w;
    }
}

void box_terrain_watch_fini(
    ecs_world_t *world,
    box_terrain_watch_t *w)
{
    box_terrain_watches_t *s = world ? box_terrain_watches(world) : NULL;
    int32_t i;
    for (i = 0; s && i < ecs_vec_count(&s->list); i ++) {
        if (ecs_vec_get_t(&s->list, box_terrain_watch_t*, i)[0] == w) {
            ecs_vec_remove_t(&s->list, box_terrain_watch_t*, i);
            break;
        }
    }

    ecs_map_fini(&w->entities);
    ecs_vec_fini_t(NULL, &w->kinds, ecs_id_t);
}

void box_terrain_watch_kind(
    ecs_world_t *world,
    box_terrain_watch_t *w,
    ecs_id_t id)
{
    box_terrain_watches_t *s = box_terrain_watches(world);
    if (!s || !id) {
        goto done;
    }

    if (!ecs_map_get(&s->kinds, id)) {
        ecs_entity_t o = box_state_observer(world, TerrainWatches, {
            .entity = ecs_entity(world, { .parent = s->module }),
            .query.terms = {{ .id = id }},
            .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
            .events = { EcsOnAdd, EcsOnSet, EcsOnRemove },
            .callback = BoxTerrainWatchOnKind
        });
        ecs_map_insert(&s->kinds, id, o);
    }

    *ecs_vec_append_t(NULL, &w->kinds, ecs_id_t) = id;
    w->revision ++;
done:
    return;
}

void box_terrain_watch_value(
    ecs_world_t *world,
    ecs_id_t id)
{
    box_terrain_watches_t *s = box_terrain_watches(world);
    const ecs_type_info_t *ti = id ? ecs_get_type_info(world, id) : NULL;
    if (!s || !id || ecs_map_get(&s->values, id)) {
        goto done;
    }

    ecs_entity_t o = box_state_observer(world, TerrainWatches, {
        .entity = ecs_entity(world, { .parent = s->module }),
        .query.terms = {{ .id = id }},
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = { ti && ti->size ? EcsOnSet : EcsOnAdd, EcsOnRemove },
        .callback = BoxTerrainWatchOnEntity
    });
    ecs_map_insert(&s->values, id, o);
done:
    return;
}

void box_terrain_watch_any(
    ecs_world_t *world,
    box_terrain_watch_t *w)
{
    box_terrain_watches_t *s = box_terrain_watches(world);
    ecs_id_t ids[4] = { EcsWildcard, ecs_pair(EcsWildcard, EcsWildcard),
        ecs_pair(EcsChildOf, EcsWildcard), ecs_id(EcsParent) };
    int32_t i;
    bool made = !s || s->any[0];
    w->any = true;
    for (i = 0; !made && i < 4; i ++) {
        s->any[i] = box_state_observer(world, TerrainWatches, {
            .entity = ecs_entity(world, { .parent = s->module }),
            .query.terms = {{ .id = ids[i] }},
            .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
            .events = { EcsOnAdd, EcsOnSet, EcsOnRemove },
            .callback = BoxTerrainWatchOnAny
        });
    }
}

void box_terrain_watch_clear(
    box_terrain_watch_t *w)
{
    ecs_map_clear(&w->entities);
    w->dynamic = false;
}

void box_terrain_watch_add(
    const ecs_world_t *world,
    box_terrain_watch_t *w,
    ecs_entity_t e)
{
    int32_t depth;
    if (!e || !ecs_is_alive(world, e)) {
        goto done;
    }

    w->dynamic |= !w->any && box_transform_dynamic(world, ecs_get_table(world, e));
    for (depth = 0; e && depth < 64; depth ++) {
        if (ecs_map_get(&w->entities, e)) {
            break;
        }

        ecs_map_insert(&w->entities, e, 1);
        e = ecs_get_parent(world, e);
    }

done:
    return;
}

bool box_terrain_watch_take(
    ecs_world_t *world,
    box_terrain_watch_t *w)
{
    box_terrain_watches_t *s = box_terrain_watches(world);
    if (s && !s->followed) {
        box_terrain_watch_values(world, s);
    }

    bool result = w->dynamic || w->revision != w->seen;
    w->seen = w->revision;

    return result;
}

void box_terrain_watch_touch(
    const ecs_world_t *world)
{
    box_terrain_watches_t *s = box_terrain_watches(world);
    int32_t i;
    for (i = 0; s && i < ecs_vec_count(&s->list); i ++) {
        ecs_vec_get_t(&s->list, box_terrain_watch_t*, i)[0]->revision ++;
    }
}

/** Check whether the modifiers or the areas of a terrain changed something in their update, so
 * that the next update runs too: they dirtied a rectangle, or a modifier still probes the ground.
 *
 * @param world The world
 * @param e The terrain
 * @return Whether they did
 */
bool box_terrain_derived_busy(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, e);
    const TerrainPalette *p = ecs_get(world, e, TerrainPalette);

    const box_terrain_tiles_t *tiles = box_terrain_tiles_get(world, e);

    const box_terrain_query_t *query = box_terrain_query_get(world, e);

    return (query && query->edit_pending) || (tiles && tiles->edit_pending) ||
        (mods && (ecs_vec_count(&mods->dirty) || mods->probing)) ||
        (p && p->areas && ecs_vec_count(&p->areas->dirty));
}

/** Take the palette of a terrain whose biome did not change into its frame, as
 * box_terrain_biome_update writes it.
 *
 * @param world The world
 * @param f The terrain in this frame
 */
void box_terrain_biome_kept(
    const ecs_world_t *world,
    box_terrain_frame_t *f)
{
    const TerrainPalette *p = ecs_get(world, f->entity, TerrainPalette);
    if (p && p->layers && p->container) {
        f->rules = p->rules;
        f->stack = p->stack;
        f->palette = true;
    }
}

void box_terrain_watch_import(
    ecs_world_t *world)
{
    box_terrain_watches_t *s = ecs_os_calloc_t(box_terrain_watches_t);
    ecs_vec_init_t(NULL, &s->list, box_terrain_watch_t*, 0);
    ecs_map_init(&s->kinds, NULL);
    ecs_map_init(&s->values, NULL);
    s->module = ecs_get_scope(world);
    ECS_COMPONENT_DEFINE(world, TerrainWatches);
    box_state_hooks_whole(world, TerrainWatches, box_terrain_watches_free);
    ecs_singleton_set(world, TerrainWatches, { .state = s });
}
