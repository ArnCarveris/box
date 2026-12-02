/**
 * @file graph/kinds.c
 * @brief The registry of the node kinds of a graph module.
 */

#include "graph.h"

void box_graph_kinds_init(
    box_graph_kinds_t *k,
    box_graph_kind_fini_t fini)
{
    ecs_vec_init_t(NULL, &k->kinds, void*, 0);
    ecs_map_init(&k->components, NULL);
    k->fini = fini;
}

void box_graph_kinds_fini(
    box_graph_kinds_t *k)
{
    int32_t i, count = ecs_vec_count(&k->kinds);
    for (i = 0; i < count; i ++) {
        void *kind = *ecs_vec_get_t(&k->kinds, void*, i);
        k->fini(kind);
        ecs_os_free(kind);
    }

    ecs_vec_fini_t(NULL, &k->kinds, void*);
    ecs_map_fini(&k->components);
}

int32_t box_graph_kinds_count(
    const box_graph_kinds_t *k)
{
    return ecs_vec_count(&k->kinds);
}

void* box_graph_kind(
    const box_graph_kinds_t *k,
    int32_t id)
{
    void *result = NULL;
    if (id > 0 && id <= ecs_vec_count(&k->kinds)) {
        result = *ecs_vec_get_t(&k->kinds, void*, id - 1);
    }

    return result;
}

void* box_graph_kind_of(
    const box_graph_kinds_t *k,
    ecs_entity_t component)
{
    ecs_map_val_t *id = ecs_map_get(&k->components, component);

    return id ? box_graph_kind(k, (int32_t)*id) : NULL;
}

void* box_graph_kind_put(
    ecs_world_t *world,
    box_graph_kinds_t *k,
    ecs_entity_t component,
    void *kind,
    ecs_size_t size,
    ecs_iter_action_t changed,
    int32_t *id)
{
    ecs_map_val_t *existing = ecs_map_get(&k->components, component);
    void *result = kind;
    if (existing) {
        result = box_graph_kind(k, (int32_t)*existing);
        *id = (int32_t)*existing;
        k->fini(result);
        ecs_os_memcpy(result, kind, size);
        ecs_os_free(kind);
    } else {
        *ecs_vec_append_t(NULL, &k->kinds, void*) = kind;
        *id = ecs_vec_count(&k->kinds);
        ecs_map_insert(&k->components, component, (ecs_map_val_t)*id);
        ecs_observer(world, {
            .query.terms = {{ .id = component }},
            .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
            .events = { EcsOnSet, EcsOnRemove },
            .callback = changed
        });
    }

    return result;
}
