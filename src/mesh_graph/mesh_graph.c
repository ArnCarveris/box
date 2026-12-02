/**
 * @file mesh_graph/mesh_graph.c
 * @brief The box.mesh module: the MeshGraph shape, the node kind registry and the systems that
 * build and wait for the evaluations.
 */

#define BOX_MESH_GRAPH_IMPL
#include "mesh_graph.h"
#include "../geometry/mesh_cache.h"
#include "../jobs/jobs.h"

/** Singleton that owns the state of the mesh graphs of a world */
typedef struct MeshGraphRegistry {
    box_mesh_graphs_t *graphs; /**< The state */
} MeshGraphRegistry;

/** Component id of MeshGraphRegistry */
static ECS_COMPONENT_DECLARE(MeshGraphRegistry);

ECS_COMPONENT_DECLARE(MeshGraphRecord);

box_mesh_graphs_t* box_mesh_graphs_get(
    const ecs_world_t *world)
{
    return box_state(world, MeshGraphRegistry);
}

box_mg_kind_t* box_mesh_kind(
    const box_mesh_graphs_t *g,
    int32_t id)
{
    box_mg_kind_t *result = NULL;
    if (g && id > 0 && id <= ecs_vec_count(&g->kinds)) {
        result = *ecs_vec_get_t(&g->kinds, box_mg_kind_t*, id - 1);
    }

    return result;
}

box_mg_kind_t* box_mesh_kind_of(
    const box_mesh_graphs_t *g,
    ecs_entity_t component)
{
    ecs_map_val_t *id = ecs_map_get(&g->kind_index, component);

    return id ? box_mesh_kind(g, (int32_t)*id) : NULL;
}

box_mg_record_t* box_mesh_graph_record(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    box_mg_record_t *r = ecs_is_alive(world, e) ? ecs_get_mut(world, e, MeshGraphRecord) : NULL;

    return r && r->entity ? r : NULL;
}

void box_mesh_graph_queue(
    box_mesh_graphs_t *g,
    box_mg_record_t *r)
{
    if (!r->queued) {
        r->queued = true;
        *ecs_vec_append_t(NULL, &g->dirty, ecs_entity_t) = r->entity;
    }
}

void box_mesh_graph_dirty(
    box_mesh_graphs_t *g,
    box_mg_record_t *r)
{
    r->dirty = true;
    box_mesh_graph_queue(g, r);
}

void box_mesh_graphs_touch(
    const ecs_world_t *world,
    box_mesh_graphs_t *g,
    ecs_entity_t e)
{
    int32_t i, count;
    if (!e) {
        ecs_iter_t it = ecs_each(world, MeshGraphRecord);
        while (ecs_each_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                box_mg_record_t *r = ecs_field_at(&it, MeshGraphRecord, 0, i);
                if (r->entity) {
                    box_mesh_graph_dirty(g, r);
                }
            }
        }

        goto done;
    }

    const ecs_vec_t *records = ecs_map_get_deref(&g->reached, ecs_vec_t, e);
    count = records ? ecs_vec_count(records) : 0;
    for (i = 0; i < count; i ++) {
        ecs_entity_t entity = *ecs_vec_get_t(records, ecs_entity_t, i);
        box_mg_record_t *r = box_mesh_graph_record(world, entity);
        if (r) {
            box_mesh_graph_dirty(g, r);
        }
    }

done:
    return;
}

/** Build the graphs again that reached an entity whose node component or source component was
 * set or removed, also when it is deleted.
 *
 * @param it The iterator of the observer
 */
static void BoxMeshNodeChanged(
    ecs_iter_t *it)
{
    box_mesh_graphs_t *g = box_mesh_graphs_get(it->world);
    int32_t i;
    if (!g || ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        box_mesh_graphs_touch(it->world, g, it->entities[i]);
    }

done:
    return;
}

/** Free what a kind owns.
 *
 * @param kind The kind
 */
static void box_mesh_kind_fini(
    box_mg_kind_t *kind)
{
    int32_t i;
    for (i = 0; i < kind->input_count; i ++) {
        ecs_os_free(ECS_CONST_CAST(char*, kind->inputs[i].name));
    }

    ecs_os_free(kind->params);
}

/** Whether a member of a node component is an input: an ecs_entity_t, or an
 * ecs_vec(ecs_entity_t) for a list.
 *
 * @param world The world
 * @param member The member
 * @param list Receives whether the member is a list
 * @return Whether the member is an input
 */
static bool box_mesh_kind_member_port(
    const ecs_world_t *world,
    const ecs_member_t *member,
    bool *list)
{
    const EcsVector *vector = ecs_get(world, member->type, EcsVector);
    *list = vector && vector->type == ecs_id(ecs_entity_t);

    return !member->count && (*list || member->type == ecs_id(ecs_entity_t));
}

/** Find the member of an input of a node kind.
 *
 * @param members The members of the component
 * @param count Number of members
 * @param name Name of the input
 * @return The member, NULL when the component has none of that name
 */
static const ecs_member_t* box_mesh_kind_member(
    const ecs_member_t *members,
    int32_t count,
    const char *name)
{
    const ecs_member_t *result = NULL;
    int32_t i;
    for (i = 0; i < count && !result; i ++) {
        if (!ecs_os_strcmp(members[i].name, name)) {
            result = &members[i];
        }
    }

    return result;
}

/** Copy the description of a node kind into a kind, checking it. The parameters are the
 * members of the component that are not inputs.
 *
 * @param world The world
 * @param kind The kind, its names receive copies
 * @param desc The description
 * @return 0 on success, -1 when the description is invalid
 */
static int box_mesh_kind_fill(
    const ecs_world_t *world,
    box_mg_kind_t *kind,
    const box_mesh_node_desc_t *desc)
{
    const ecs_type_info_t *ti = ecs_get_type_info(world, desc->component);
    const EcsStruct *st = ecs_get(world, desc->component, EcsStruct);
    const ecs_member_t *members = NULL;
    int32_t i, count = 0, result = 0;
    int32_t callbacks = (desc->capture != NULL) + (desc->eval != NULL);
    bool seed = false, list = false, detail = (desc->flags & BOX_MESH_NODE_DETAIL) != 0;
    kind->component = desc->component;
    kind->size = ti ? ti->size : 0;
    kind->output = desc->output;
    kind->capture = desc->capture;
    kind->eval = desc->eval;
    kind->lod = desc->lod;
    kind->lod_rule = desc->lod_rule;
    kind->flags = desc->flags;
    if (!ti || !st) {
        result = -1;
        goto done;
    }

    members = ecs_vec_first_t(&st->members, ecs_member_t);
    count = ecs_vec_count(&st->members);
    kind->params = count ? ecs_os_malloc_n(box_mg_param_t, count) : NULL;
    for (i = 0; i < count; i ++) {
        const ecs_type_info_t *member_ti = ecs_get_type_info(world, members[i].type);
        if (box_mesh_kind_member_port(world, &members[i], &list)) {
            continue;
        }

        if (!member_ti || (member_ti->hooks.flags & ECS_TYPE_HOOK_DTOR)) {
            result = -1;
        }

        kind->params[kind->param_count ++] = (box_mg_param_t){
            .offset = members[i].offset,
            .size = members[i].size
        };
        seed = seed || !ecs_os_strcmp(members[i].name, "seed");
    }

    for (i = 0; i < BOX_MESH_NODE_INPUTS && desc->inputs[i].name; i ++) {
        const ecs_member_t *member = box_mesh_kind_member(members, count, desc->inputs[i].name);
        kind->inputs[i] = (box_mg_port_t){
            .name = ecs_os_strdup(desc->inputs[i].name),
            .offset = member ? member->offset : 0,
            .type = desc->inputs[i].type,
            .optional = desc->inputs[i].optional
        };
        kind->input_count ++;
        if (!member || !box_mesh_kind_member_port(world, member, &kind->inputs[i].list)) {
            result = -1;
        }
    }

    if (desc->lod_rule.kind != BOX_MESH_LOD_NONE && (desc->lod_rule.value < 0 ||
        desc->lod_rule.rate < 0 || desc->lod_rule.value + ECS_SIZEOF(float) > kind->size ||
        desc->lod_rule.rate + ECS_SIZEOF(float) > kind->size))
    {
        result = -1;
    }

    if (callbacks != (detail ? 0 : 1) || (detail && !kind->input_count) ||
        ((desc->flags & BOX_MESH_NODE_RANDOM) && !seed))
    {
        result = -1;
    }

done:
    return result;
}

/** Describe a node kind in the reflected MeshNodeKind of its component.
 *
 * @param world The world
 * @param kind The kind
 */
static void box_mesh_kind_reflect(
    ecs_world_t *world,
    const box_mg_kind_t *kind)
{
    MeshNodeKind value = {
        .id = kind->id,
        .output = kind->output,
        .input_count = kind->input_count,
        .source = kind->capture != NULL,
        .random = (kind->flags & BOX_MESH_NODE_RANDOM) != 0,
        .detail = kind->lod != NULL || kind->lod_rule.kind != BOX_MESH_LOD_NONE ||
            (kind->flags & BOX_MESH_NODE_DETAIL) != 0
    };
    int32_t i;
    for (i = 0; i < kind->input_count; i ++) {
        value.inputs[i].name = kind->inputs[i].name;
        value.inputs[i].type = kind->inputs[i].type;
        value.inputs[i].list = kind->inputs[i].list;
        value.inputs[i].optional = kind->inputs[i].optional;
    }

    ecs_set_ptr(world, kind->component, MeshNodeKind, &value);
}

int32_t box_mesh_node_register(
    ecs_world_t *world,
    const box_mesh_node_desc_t *desc)
{
    box_mesh_graphs_t *g = box_mesh_graphs_get(world);
    box_mg_kind_t *kind = NULL, *existing = NULL;
    int32_t result = 0;
    if (!g || !desc || !desc->component) {
        ecs_err("box_mesh_node_register: invalid node kind description");
        goto done;
    }

    existing = box_mesh_kind_of(g, desc->component);
    kind = ecs_os_calloc_t(box_mg_kind_t);
    if (box_mesh_kind_fill(world, kind, desc)) {
        char *name = ecs_get_path(world, desc->component);
        ecs_err("box_mesh_node_register: node kind '%s' needs capture or eval, a reflected "
            "component whose inputs are entity members, and a seed when it is random", name);
        ecs_os_free(name);
        box_mesh_kind_fini(kind);
        ecs_os_free(kind);
        goto done;
    }

    if (existing) {
        kind->id = existing->id;
        box_mesh_kind_fini(existing);
        *existing = *kind;
        ecs_os_free(kind);
        kind = existing;
    } else {
        kind->id = ecs_vec_count(&g->kinds) + 1;
        *ecs_vec_append_t(NULL, &g->kinds, box_mg_kind_t*) = kind;
        ecs_map_insert(&g->kind_index, desc->component, (ecs_map_val_t)kind->id);
        ecs_observer(world, {
            .query.terms = {{ .id = desc->component }},
            .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
            .events = { EcsOnSet, EcsOnRemove },
            .callback = BoxMeshNodeChanged
        });
    }

    result = kind->id;
    box_mesh_kind_reflect(world, kind);
    box_mesh_graphs_touch(world, g, 0);
done:
    return result;
}

/** Drop a user of an output record, freeing it with the last.
 *
 * @param g The state
 * @param node The output node
 * @param shape The shape entity that stops using it
 */
static void box_mesh_graph_output_release(
    box_mesh_graphs_t *g,
    ecs_entity_t node,
    ecs_entity_t shape)
{
    box_mg_output_t *out = ecs_map_get_deref(&g->outputs, box_mg_output_t, node);
    ecs_entity_t *users = out ? ecs_vec_first_t(&out->users, ecs_entity_t) : NULL;
    int32_t i, count = out ? ecs_vec_count(&out->users) : 0;
    for (i = 0; i < count; i ++) {
        if (users[i] == shape) {
            users[i] = users[-- count];
            ecs_vec_remove_last(&out->users);
            break;
        }
    }

    if (out && !count) {
        box_mesh_graph_output_clear(out);
        ecs_vec_fini_t(NULL, &out->users, ecs_entity_t);
        ecs_map_remove_free(&g->outputs, node);
    }
}

/** Track the MeshGraph shapes that are set: a new graph or another output builds again, the
 * new output showing the mesh of the old one until it has its own. A set with the same output
 * changes nothing, as a mesh delivered to the shape sets it.
 *
 * @param it The iterator of the observer
 */
static void BoxMeshGraphOnSet(
    ecs_iter_t *it)
{
    box_mesh_graphs_t *g = box_mesh_graphs_get(it->world);
    const MeshGraph *graphs = ecs_field(it, MeshGraph, 0);
    int32_t i;
    if (!g) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        box_mg_record_t *r = ecs_get_mut(it->world, e, MeshGraphRecord);
        bool added = !r->entity;
        r->entity = e;

        int32_t levels = graphs[i].levels > 1 ? graphs[i].levels : 1;
        levels = levels < BOX_LOD_LEVELS_MAX ? levels : BOX_LOD_LEVELS_MAX;
        if (!added && r->output == graphs[i].output) {
            if (r->levels != levels) {
                box_mesh_graph_dirty(g, r);
            }

            r->levels = levels;
            continue;
        }

        r->levels = levels;
        box_mg_output_t *out = box_mesh_graph_output(g, graphs[i].output);
        *ecs_vec_append_t(NULL, &out->users, ecs_entity_t) = e;
        const box_mg_output_t *old = r->output
            ? ecs_map_get_deref(&g->outputs, box_mg_output_t, r->output)
            : NULL;
        if (old && old->value && !out->value) {
            box_mesh_graph_output_copy(out, old);
        }

        if (r->output) {
            box_mesh_graph_output_release(g, r->output, e);
        }

        r->output = graphs[i].output;
        box_mesh_graph_dirty(g, r);
    }

done:
    return;
}

/** Forget the MeshGraph shapes that lose their MeshGraph or are deleted.
 *
 * @param it The iterator of the observer
 */
static void BoxMeshGraphOnRemove(
    ecs_iter_t *it)
{
    box_mesh_graphs_t *g = box_mesh_graphs_get(it->world);
    bool live = it->other_table && ecs_table_get_type(it->other_table)->count;
    int32_t i;
    if (!g || ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        box_mg_record_t *r = box_mesh_graph_record(it->world, e);
        if (!r) {
            continue;
        }

        if (r->flight) {
            box_mg_plan_drop(r->flight, r->flight_target);
        }

        box_mesh_graph_unreach(g, r);
        if (r->output) {
            box_mesh_graph_output_release(g, r->output, e);
        }

        ecs_vec_t reached = r->reached;
        *r = (box_mg_record_t){ .reached = reached };
        if (live) {
            ecs_remove(it->stage, e, MeshGraphStatus);
        }
    }

done:
    return;
}

/** Find the output a MeshGraph names.
 *
 * @param world The world
 * @param graph The MeshGraph
 * @return The output, NULL for none
 */
static const box_mg_output_t* box_mesh_graph_output_of(
    const ecs_world_t *world,
    const MeshGraph *graph)
{
    const box_mesh_graphs_t *g = box_mesh_graphs_get(world);

    return g && graph->output
        ? ecs_map_get_deref(&g->outputs, box_mg_output_t, graph->output)
        : NULL;
}

/** Key of a level of a MeshGraph.
 *
 * The key of level 0 is the content hash of the levels delivered for its output and the size of
 * the mesh of level 0, all zero before the first, and the levels of detail of the graph in f[1],
 * as the mesh cache keeps the MeshGraph of the first shape of a key to make its levels from.
 *
 * The key of a later level is the content hash and the size of the mesh of the level, and the
 * level in f[0]. A level the output does not have, or whose mesh is the mesh of the level
 * before, has the key of the level before.
 *
 * @param in The MeshGraph and the level
 * @param key The key
 */
static void box_mesh_graph_key(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    const MeshGraph *graph = in->value;
    const box_mg_output_t *out = box_mesh_graph_output_of(in->world, graph);
    int32_t levels = graph->levels > 1 ? graph->levels : 1;
    int32_t level = in->level;
    if (level > 0) {
        int32_t count = out && out->levels < levels ? out->levels : levels;
        level = level < count ? level : count - 1;
    }

    while (out && level > 0 && (!out->lods[level] ||
        out->lod_hashes[level] == out->lod_hashes[level - 1]))
    {
        level --;
    }

    if (!out || level <= 0) {
        if (out && out->value) {
            key->i[0] = (int32_t)(uint32_t)(out->hash & 0xFFFFFFFFu);
            key->i[1] = (int32_t)(uint32_t)(out->hash >> 32);
            key->i[2] = out->value->mesh.vertex_count;
            key->i[3] = out->value->mesh.index_count;
            key->f[1] = (float)(levels < BOX_LOD_LEVELS_MAX ? levels : BOX_LOD_LEVELS_MAX);
        }

        goto done;
    }

    uint64_t hash = out->lod_hashes[level];
    key->i[0] = (int32_t)(uint32_t)(hash & 0xFFFFFFFFu);
    key->i[1] = (int32_t)(uint32_t)(hash >> 32);
    key->i[2] = out->lods[level]->mesh.vertex_count;
    key->i[3] = out->lods[level]->mesh.index_count;
    key->f[0] = (float)level;
done:
    return;
}

/** Give a generated mesh the per vertex data of the data.0 to data.15 attributes of a Mesh
 * value, when it has one of them: data.8 to data.15 as its upper data, when it has one of
 * those.
 *
 * @param m The Mesh value
 * @param mesh The generated mesh, with its vertices
 */
static void box_mesh_graph_data(
    const box_mg_mesh_t *m,
    box_mesh_t *mesh)
{
    float *channels[16];
    bool any = false, upper = false;
    int32_t i, k;
    box_mg_data_find(m->attrs, m->attr_count, channels);
    for (k = 0; k < 16; k ++) {
        any = any || channels[k];
        upper = upper || (k >= 8 && channels[k]);
    }

    for (i = 0; any && i < m->vertex_count; i ++) {
        vec4 d[4];
        for (k = 0; k < 16; k ++) {
            d[k / 4][k % 4] = channels[k] ? channels[k][i] : 0.0f;
        }

        box_mesh_vertex_data(mesh, i, d[0], d[1]);
        if (upper) {
            box_mesh_vertex_data_upper(mesh, i, d[2], d[3]);
        }
    }
}

/** Generate the mesh of a MeshGraph from the value delivered for its output.
 *
 * @param in The MeshGraph
 * @param key The key
 * @param mesh The mesh
 */
static void box_mesh_graph_generate(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    const box_mg_output_t *out = box_mesh_graph_output_of(in->world, in->value);
    int32_t level = (int32_t)key->f[0], i;
    level = level > 0 && level < BOX_LOD_LEVELS_MAX ? level : 0;
    const box_mg_value_t *v = out ? (level ? out->lods[level] : out->value) : NULL;
    uint64_t hash = out ? (level ? out->lod_hashes[level] : out->hash) : 0;
    const box_mg_mesh_t *m = v ? &v->mesh : NULL;
    if (!m || key->i[0] != (int32_t)(uint32_t)(hash & 0xFFFFFFFFu) ||
        key->i[1] != (int32_t)(uint32_t)(hash >> 32) || !m->vertex_count ||
        !m->index_count)
    {
        goto done;
    }

    mesh->vertices = ecs_os_malloc_n(box_vertex_t, m->vertex_count);
    mesh->indices = ecs_os_malloc_n(uint32_t, m->index_count);
    mesh->vertex_count = mesh->vertex_capacity = m->vertex_count;
    mesh->index_count = mesh->index_capacity = m->index_count;
    for (i = 0; i < m->vertex_count; i ++) {
        glm_vec3_copy(m->positions[i], mesh->vertices[i].position);
        glm_vec3_copy(m->normals[i], mesh->vertices[i].normal);
        glm_vec2_copy(m->uvs[i], mesh->vertices[i].uv);
    }

    ecs_os_memcpy_n(mesh->indices, m->indices, uint32_t, m->index_count);
    box_mesh_graph_data(m, mesh);
done:
    return;
}

/** Build the graphs that changed, or wait for a node or a source, at the end of the frame.
 *
 * @param it The iterator of the system
 */
static void BoxMeshGraphBuild(
    ecs_iter_t *it)
{
    box_mesh_graphs_t *g = box_mesh_graphs_get(it->world);
    if (g) {
        box_mesh_graphs_build(it->stage, g);
    }
}

/** Free the reached entities of records.
 *
 * @param ptr The records
 * @param count Number of records
 * @param ti The type info
 */
static void box_mesh_record_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    box_mg_record_t *r = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_vec_fini_t(NULL, &r[i].reached, ecs_entity_t);
    }
}

/** Move records, which keep their reached entities.
 *
 * @param dst_ptr The destination records
 * @param src_ptr The source records, left empty
 * @param count Number of records
 * @param ti The type info
 */
static void box_mesh_record_move(
    void *dst_ptr,
    void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    box_mg_record_t *dst = dst_ptr, *src = src_ptr;
    int32_t i;
    box_mesh_record_dtor(dst_ptr, count, ti);
    for (i = 0; i < count; i ++) {
        dst[i] = src[i];
        src[i] = (box_mg_record_t){0};
    }
}

/** Copy records as new records: the build state belongs to the entity it was built for, so a
 * copy builds again when its MeshGraph is set.
 *
 * @param dst_ptr The destination records
 * @param src_ptr The source records
 * @param count Number of records
 * @param ti The type info
 */
static void box_mesh_record_copy(
    void *dst_ptr,
    const void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    box_mg_record_t *dst = dst_ptr;
    int32_t i;
    (void)src_ptr;
    box_mesh_record_dtor(dst_ptr, count, ti);
    for (i = 0; i < count; i ++) {
        dst[i] = (box_mg_record_t){0};
    }
}

/** Free the state of the mesh graphs of a world.
 *
 * @param ctx The state
 */
static void box_mesh_graphs_fini(
    void *ctx)
{
    box_mesh_graphs_t *g = ctx;
    int32_t i, count = ecs_vec_count(&g->kinds);
    for (i = 0; i < count; i ++) {
        box_mg_kind_t *kind = *ecs_vec_get_t(&g->kinds, box_mg_kind_t*, i);
        box_mesh_kind_fini(kind);
        ecs_os_free(kind);
    }

    ecs_vec_fini_t(NULL, &g->kinds, box_mg_kind_t*);
    ecs_map_fini(&g->kind_index);
    ecs_map_iter_t it = ecs_map_iter(&g->outputs);
    while (ecs_map_next(&it)) {
        box_mg_output_t *out = ecs_map_ptr(&it);
        box_mesh_graph_output_clear(out);
        ecs_vec_fini_t(NULL, &out->users, ecs_entity_t);
        ecs_os_free(out);
    }

    ecs_map_fini(&g->outputs);
    it = ecs_map_iter(&g->reached);
    while (ecs_map_next(&it)) {
        ecs_vec_t *records = ecs_map_ptr(&it);
        ecs_vec_fini_t(NULL, records, ecs_entity_t);
        ecs_os_free(records);
    }

    ecs_map_fini(&g->reached);
    ecs_vec_fini_t(NULL, &g->dirty, ecs_entity_t);
    box_mg_cache_fini(g);

    ecs_os_free(g);
}

/* Registers a component under its C type and names it after, as box.texture does. */
#define BOX_MESH_COMPONENT(world, T, name)\
    ECS_META_COMPONENT(world, T);\
    ecs_set_name(world, ecs_id(T), name)

/** Register the components of box.mesh: box.mesh.Graph, box.mesh.Status, box.mesh.NodeKind and
 * the nodes in box.mesh.nodes, such as box.mesh.nodes.Tube.
 *
 * @param world The world, in the scope of box.mesh
 */
static void box_mesh_register(
    ecs_world_t *world)
{
    ecs_entity_t module = ecs_get_scope(world);
    ecs_entity_t nodes = ecs_entity(world, { .name = "nodes" });
    ecs_add_id(world, nodes, EcsModule);

    ecs_set_name_prefix(world, "MeshValue");
    BOX_MESH_COMPONENT(world, MeshValueType, "ValueType");
    ecs_set_name_prefix(world, "MeshBranch");
    BOX_MESH_COMPONENT(world, MeshBranchDistribution, "BranchDistribution");
    ecs_set_name_prefix(world, "MeshEnvelope");
    BOX_MESH_COMPONENT(world, MeshEnvelopeShape, "EnvelopeShape");
    ecs_set_name_prefix(world, "MeshLeaf");
    BOX_MESH_COMPONENT(world, MeshLeafPlacement, "LeafPlacement");
    BOX_MESH_COMPONENT(world, MeshLeafOrientation, "LeafOrientation");
    ecs_set_name_prefix(world, "MeshCard");
    BOX_MESH_COMPONENT(world, MeshCardShape, "CardShape");
    ecs_set_name_prefix(world, "MeshCrown");
    BOX_MESH_COMPONENT(world, MeshCrownShape, "CrownShape");
    ecs_set_name_prefix(world, "MeshNeedle");
    BOX_MESH_COMPONENT(world, MeshNeedleStyle, "NeedleStyle");
    ecs_set_name_prefix(world, NULL);
    BOX_MESH_COMPONENT(world, MeshGraph, "Graph");
    BOX_MESH_COMPONENT(world, MeshGraphStatus, "Status");
    BOX_MESH_COMPONENT(world, MeshGraphCache, "Cache");
    BOX_MESH_COMPONENT(world, MeshNodePort, "Port");
    BOX_MESH_COMPONENT(world, MeshNodeKind, "NodeKind");

    ecs_set_scope(world, nodes);
    ecs_set_name_prefix(world, "Mesh");
    ECS_META_COMPONENT(world, MeshShape);
    ECS_META_COMPONENT(world, MeshMesh3);
    ECS_META_COMPONENT(world, MeshPath);
    ECS_META_COMPONENT(world, MeshTransform);
    ECS_META_COMPONENT(world, MeshMerge);
    ECS_META_COMPONENT(world, MeshDetail);
    ECS_META_COMPONENT(world, MeshTube);
    ECS_META_COMPONENT(world, MeshPointsOnCurves);
    ECS_META_COMPONENT(world, MeshPointsOnMesh);
    ECS_META_COMPONENT(world, MeshInstanceOnPoints);
    ECS_META_COMPONENT(world, MeshDisplace);
    ECS_META_COMPONENT(world, MeshNormals);
    ECS_META_COMPONENT(world, MeshStem);
    ECS_META_COMPONENT(world, MeshBranches);
    ECS_META_COMPONENT(world, MeshPrune);
    ECS_META_COMPONENT(world, MeshPipeModel);
    ECS_META_COMPONENT(world, MeshCut);
    ECS_META_COMPONENT(world, MeshStrata);
    ECS_META_COMPONENT(world, MeshJitter);
    ECS_META_COMPONENT(world, MeshLeaves);
    ECS_META_COMPONENT(world, MeshNeedles);
    ECS_META_COMPONENT(world, MeshCards);
    ECS_META_COMPONENT(world, MeshCrown);
    ecs_set_name_prefix(world, NULL);
    ecs_set_scope(world, module);

    box_owned_hooks(world, MeshGraphStatus, BOX_OWNED_STR(MeshGraphStatus, load.error));
    box_owned_hooks(world, MeshMerge, BOX_OWNED_VEC(MeshMerge, inputs, ecs_entity_t));
    box_owned_hooks(world, MeshDetail, BOX_OWNED_VEC(MeshDetail, levels, ecs_entity_t));
    box_owned_hooks(world, MeshNodePort, BOX_OWNED_STR(MeshNodePort, name));
    box_owned_hooks(world, MeshNodeKind,
        BOX_OWNED_STR(MeshNodeKind, inputs[0].name),
        BOX_OWNED_STR(MeshNodeKind, inputs[1].name),
        BOX_OWNED_STR(MeshNodeKind, inputs[2].name),
        BOX_OWNED_STR(MeshNodeKind, inputs[3].name));
}

void box_mesh_graph_shape_init(
    ecs_world_t *world)
{
    ecs_add_pair(world, ecs_id(MeshGraph), EcsOnInstantiate, EcsInherit);
    ecs_add_pair(world, ecs_id(MeshGraphStatus), EcsOnInstantiate, EcsDontInherit);
    ECS_COMPONENT_DEFINE(world, MeshGraphRecord);
    ecs_add_id(world, ecs_id(MeshGraphRecord), EcsSparse);
    ecs_add_pair(world, ecs_id(MeshGraphRecord), EcsOnInstantiate, EcsDontInherit);
    ecs_set_hooks(world, MeshGraphRecord, {
        .ctor = flecs_default_ctor,
        .dtor = box_mesh_record_dtor,
        .move = box_mesh_record_move,
        .copy = box_mesh_record_copy
    });
    ecs_add_pair(world, ecs_id(MeshGraph), EcsWith, ecs_id(MeshGraphRecord));
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnSet" }),
        .query.terms = {{ .id = ecs_id(MeshGraph), .src.id = EcsSelf }},
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = { EcsOnSet },
        .callback = BoxMeshGraphOnSet
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnRemove" }),
        .query.terms = {{ .id = ecs_id(MeshGraph), .src.id = EcsSelf }},
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = { EcsOnRemove },
        .callback = BoxMeshGraphOnRemove
    });

    box_shape_register(world, &(box_shape_desc_t){
        .component = ecs_id(MeshGraph),
        .key = box_mesh_graph_key,
        .generate = box_mesh_graph_generate,
        .lod = true
    });

    ecs_entity_t sources[] = {
        ecs_id(ShapeMesh), ecs_id(Mesh3), ecs_id(Path3D), ecs_id(Path2D),
        ecs_id(MeshGraphStatus)
    };
    int32_t i;
    for (i = 0; i < 5; i ++) {
        ecs_observer(world, {
            .query.terms = {{ .id = sources[i], .src.id = EcsSelf }},
            .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
            .events = { EcsOnSet, EcsOnRemove },
            .callback = BoxMeshNodeChanged
        });
    }
}

void BoxMeshImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxMesh);
    ECS_IMPORT(world, BoxTypes);
    ECS_IMPORT(world, BoxApp);
    ECS_IMPORT(world, BoxJobs);
    ECS_IMPORT(world, BoxGeometry);

    box_mesh_register(world);
    ECS_COMPONENT_DEFINE(world, MeshGraphRegistry);
    box_state_hooks(world, MeshGraphRegistry, box_mesh_graphs_fini);
    box_mesh_graphs_t *g = ecs_os_calloc_t(box_mesh_graphs_t);
    ecs_vec_init_t(NULL, &g->kinds, box_mg_kind_t*, 0);
    ecs_map_init(&g->kind_index, NULL);
    ecs_map_init(&g->outputs, NULL);
    ecs_map_init(&g->reached, NULL);
    ecs_vec_init_t(NULL, &g->dirty, ecs_entity_t, 0);
    ecs_map_init(&g->cache, NULL);
    g->jobs = box_job_group_init(world, &(box_job_group_desc_t){
        .name = "mesh graph",
        .headless_wait = BOX_MESH_HEADLESS_WAIT
    });
    ecs_singleton_set(world, MeshGraphRegistry, { .graphs = g });

    box_mesh_graph_shape_init(world);
    box_mesh_nodes_source_register(world);
    box_mesh_nodes_mesh_register(world);
    box_mesh_nodes_curves_register(world);
    box_mesh_nodes_branch_register(world);
    box_mesh_nodes_foliage_register(world);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Build" }),
        .phase = EcsOnStore,
        .run = BoxMeshGraphBuild
    });
}
