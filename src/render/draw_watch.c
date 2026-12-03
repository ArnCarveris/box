/**
 * @file render/draw_watch.c
 * @brief The render input components whose writes the extract finds by change detection.
 */

#include "draw.h"
#include "draw_material.h"

/** Follow the change of a watched component in a table.
 *
 * @param world The world
 * @param d The state
 * @param watch The watch
 * @param table The table
 * @param entities The entities of the table
 * @param count Number of entities
 */
static void box_draws_watch_table(
    ecs_world_t *world,
    box_render_draws_t *d,
    const box_draw_watch_t *watch,
    const ecs_table_t *table,
    const ecs_entity_t *entities,
    int32_t count)
{
    int32_t i;
    if (watch->kind == BoxDrawWatchMaterial) {
        box_draws_materials_table_changed(world, d, watch->component, table, entities, count);
        goto done;
    }

    for (i = 0; i < count && !ecs_table_has_id(world, table, EcsPrefab); i ++) {
        if (watch->kind == BoxDrawWatchMove) {
            *ecs_vec_append_t(NULL, &d->moved, box_draw_moved_t) = (box_draw_moved_t){
                .root = entities[i], .kinds = watch->kinds
            };
        } else {
            box_draws_mark(world, d, entities[i], watch->kinds);
        }
    }

done:
    return;
}

/** Follow the change of a watched component of a prefab to the entities that inherit it, the
 * instances that do not own the component and theirs in turn.
 *
 * @param world The world
 * @param d The state
 * @param watch The watch
 * @param base The prefab
 */
static void box_draws_watch_inherited(
    ecs_world_t *world,
    box_render_draws_t *d,
    const box_draw_watch_t *watch,
    ecs_entity_t base)
{
    int32_t i;
    ecs_iter_t it = ecs_each_pair(world, EcsIsA, base);
    while (ecs_each_next(&it)) {
        if (ecs_table_has_id(world, it.table, watch->component) ||
            ecs_table_has_id(world, it.table, EcsDisabled))
        {
            continue;
        }

        box_draws_watch_table(world, d, watch, it.table, it.entities, it.count);
        for (i = 0; i < it.count && ecs_table_has_id(world, it.table, EcsPrefab); i ++) {
            box_draws_watch_inherited(world, d, watch, it.entities[i]);
        }
    }
}

void box_draws_watched(
    ecs_world_t *world,
    box_render_draws_t *d)
{
    box_draw_watch_t *watches = ecs_vec_first_t(&d->watches, box_draw_watch_t);
    int32_t w, i, count = ecs_vec_count(&d->watches);
    for (w = 0; w < count; w ++) {
        const box_draw_watch_t *watch = &watches[w];
        ecs_iter_t it;
        if (!ecs_query_changed(watch->query)) {
            continue;
        }

        it = ecs_query_iter(world, watch->query);
        while (ecs_query_next(&it)) {
            if (!ecs_iter_changed(&it)) {
                continue;
            }

            box_draws_watch_table(world, d, watch, it.table, it.entities, it.count);
            for (i = 0; i < it.count && ecs_table_has_id(world, it.table, EcsPrefab); i ++) {
                box_draws_watch_inherited(world, d, watch, it.entities[i]);
            }
        }
    }
}

void box_draws_watch(
    ecs_world_t *world,
    const char *name,
    ecs_entity_t component,
    box_draw_watch_kind_t kind,
    uint8_t kinds)
{
    box_render_draws_t *d = box_draws_state(world);
    ecs_query_t *query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = name }),
        .terms = {{ .id = component, .src.id = EcsSelf, .inout = EcsIn }},
        .flags = EcsQueryMatchPrefab | EcsQueryDetectChanges,
        .cache_kind = EcsQueryCacheAuto
    });

    *ecs_vec_append_t(NULL, &d->watches, box_draw_watch_t) = (box_draw_watch_t){
        .query = query, .component = component, .kind = (uint8_t)kind, .kinds = kinds
    };
}
