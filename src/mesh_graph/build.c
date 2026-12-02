/**
 * @file mesh_graph/build.c
 * @brief Builds the plans of the mesh graphs that changed, evaluates them on the job system and
 * delivers their meshes on the main thread.
 */

#include "mesh_graph.h"
#include "../jobs/jobs.h"

/** A job that evaluates one connected component of a plan */
typedef struct box_mg_job_t {
    box_mg_plan_t *plan;         /**< The plan, shared by the jobs of its components */
    int32_t component;           /**< The component the job evaluates */
    double time;                 /**< Seconds the evaluation took */
} box_mg_job_t;

void box_mesh_graph_status(
    ecs_world_t *world,
    const box_mg_record_t *r,
    LoadState state,
    const char *error)
{
    MeshGraphStatus *status = ecs_ensure(world, r->entity, MeshGraphStatus);
    ecs_os_free(status->load.error);
    status->load.state = state;
    status->load.error = state == LoadFailed && error ? ecs_os_strdup(error) : NULL;
    status->levels = status->levels > 0 ? status->levels : 1;
    ecs_modified(world, r->entity, MeshGraphStatus);
}

/** Write the mesh a record delivered to its status, which the next status write announces.
 *
 * @param world The world or a stage
 * @param r The record
 * @param values The value of each level
 * @param levels Number of levels
 * @param changed Whether the mesh changed, which makes it a new revision
 * @param time Seconds of the evaluation of a new revision
 */
static void box_mesh_graph_status_mesh(
    ecs_world_t *world,
    const box_mg_record_t *r,
    box_mg_value_t *const *values,
    int32_t levels,
    bool changed,
    float time)
{
    MeshGraphStatus *status = ecs_ensure(world, r->entity, MeshGraphStatus);
    int32_t l;
    if (changed || !status->load.revision) {
        status->load.revision ++;
        status->time = time;
    }

    status->vertices = values[0]->mesh.vertex_count;
    status->triangles = values[0]->mesh.index_count / 3;
    status->levels = levels;
    for (l = 0; l < BOX_LOD_LEVELS_MAX; l ++) {
        const box_mg_value_t *v = l < levels ? values[l] : NULL;
        status->level_vertices[l] = v ? v->mesh.vertex_count : 0;
        status->level_triangles[l] = v ? v->mesh.index_count / 3 : 0;
    }
}

uint64_t box_mesh_graph_levels_hash(
    const uint64_t *hashes,
    int32_t levels)
{
    uint64_t result = hashes[0];
    if (levels > 1) {
        result = box_mg_hash(result, &levels, ECS_SIZEOF(int32_t));
        result = box_mg_hash(result, &hashes[1], ECS_SIZEOF(uint64_t) * (levels - 1));
        result = result ? result : 1;
    }

    return result;
}

/** Check whether an output has the values of levels, as the first levels of its own: graphs
 * that name one output with fewer levels than another draw the levels of the other.
 *
 * @param out The output
 * @param hashes The hash of each level
 * @param levels Number of levels
 * @return Whether it has them
 */
static bool box_mesh_graph_output_has(
    const box_mg_output_t *out,
    const uint64_t *hashes,
    int32_t levels)
{
    bool result = out && out->value && out->levels >= levels;
    int32_t l;
    if (result && out->levels == levels) {
        result = out->hash == box_mesh_graph_levels_hash(hashes, levels);
    }

    for (l = 0; result && out->levels > levels && l < levels; l ++) {
        result = out->lod_hashes[l] == hashes[l];
    }

    return result;
}

void box_mesh_graph_output_clear(
    box_mg_output_t *out)
{
    int32_t l;
    box_mg_value_release(out->value);
    out->value = NULL;
    out->hash = 0;
    for (l = 0; l < BOX_LOD_LEVELS_MAX; l ++) {
        box_mg_value_release(out->lods[l]);
        out->lods[l] = NULL;
        out->lod_hashes[l] = 0;
    }

    out->levels = 0;
}

void box_mesh_graph_output_copy(
    box_mg_output_t *dst,
    const box_mg_output_t *src)
{
    int32_t l;
    box_mesh_graph_output_clear(dst);
    dst->value = box_mg_value_keep(src->value);
    dst->hash = src->hash;
    dst->levels = src->levels;
    for (l = 0; l < BOX_LOD_LEVELS_MAX; l ++) {
        dst->lods[l] = box_mg_value_keep(src->lods[l]);
        dst->lod_hashes[l] = src->lod_hashes[l];
    }
}

box_mg_output_t* box_mesh_graph_output(
    box_mesh_graphs_t *g,
    ecs_entity_t node)
{
    box_mg_output_t *result = ecs_map_get_deref(&g->outputs, box_mg_output_t, node);
    if (!result) {
        result = ecs_map_insert_alloc_t(&g->outputs, box_mg_output_t, node);
        ecs_os_memset_t(result, 0, box_mg_output_t);
        ecs_vec_init_t(NULL, &result->users, ecs_entity_t, 0);
    }

    return result;
}

void box_mesh_graph_unreach(
    box_mesh_graphs_t *g,
    box_mg_record_t *r)
{
    const ecs_entity_t *reached = ecs_vec_first_t(&r->reached, ecs_entity_t);
    int32_t i, j, count = ecs_vec_count(&r->reached);
    for (i = 0; i < count; i ++) {
        ecs_vec_t *records = ecs_map_get_deref(&g->reached, ecs_vec_t, reached[i]);
        ecs_entity_t *entities = records ? ecs_vec_first_t(records, ecs_entity_t) : NULL;
        int32_t users = records ? ecs_vec_count(records) : 0;
        for (j = 0; j < users; j ++) {
            if (entities[j] == r->entity) {
                entities[j] = entities[-- users];
                ecs_vec_remove_last(records);
                break;
            }
        }

        if (records && !users) {
            ecs_vec_fini_t(NULL, records, ecs_entity_t);
            ecs_map_remove_free(&g->reached, reached[i]);
        }
    }

    ecs_vec_clear(&r->reached);
}

/** Count the entities a record reached, so their changes find it.
 *
 * @param g The state
 * @param r The record
 */
static void box_mesh_graph_reach(
    box_mesh_graphs_t *g,
    box_mg_record_t *r)
{
    const ecs_entity_t *reached = ecs_vec_first_t(&r->reached, ecs_entity_t);
    int32_t i, count = ecs_vec_count(&r->reached);
    for (i = 0; i < count; i ++) {
        ecs_vec_t *records = ecs_map_get_deref(&g->reached, ecs_vec_t, reached[i]);
        if (!records) {
            records = ecs_map_insert_alloc_t(&g->reached, ecs_vec_t, reached[i]);
            ecs_vec_init_t(NULL, records, ecs_entity_t, 1);
        }

        *ecs_vec_append_t(NULL, records, ecs_entity_t) = r->entity;
    }
}

void box_mesh_graph_deliver(
    ecs_world_t *world,
    box_mesh_graphs_t *g,
    ecs_entity_t output,
    box_mg_value_t *const *values,
    const uint64_t *hashes,
    int32_t levels)
{
    box_mg_output_t *out = ecs_map_get_deref(&g->outputs, box_mg_output_t, output);
    ecs_vec_t shapes;
    int32_t i, count, l;
    if (!out) {
        goto done;
    }

    for (l = 0; l < levels; l ++) {
        box_mg_value_keep(values[l]);
    }

    box_mesh_graph_output_clear(out);
    out->value = values[0];
    out->hash = box_mesh_graph_levels_hash(hashes, levels);
    out->levels = levels;
    out->lod_hashes[0] = hashes[0];
    for (l = 1; l < levels; l ++) {
        out->lods[l] = values[l];
        out->lod_hashes[l] = hashes[l];
    }

    box_mg_cache_trim(world, g);
    shapes = ecs_vec_copy_t(NULL, &out->users, ecs_entity_t);

    count = ecs_vec_count(&shapes);
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&shapes, ecs_entity_t, i);
        if (ecs_is_alive(world, e) && ecs_owns(world, e, MeshGraph)) {
            ecs_modified(world, e, MeshGraph);
        }
    }

    ecs_vec_fini_t(NULL, &shapes, ecs_entity_t);
done:
    return;
}

/** Give a record the values of the levels of its output, as a newer mesh than the one it has.
 *
 * @param world The world or a stage
 * @param g The state
 * @param r The record
 * @param output The output node the values are of
 * @param plan The plan
 * @param nodes The output node of the plan of each level, with its value
 * @param levels Number of levels
 * @param generation Generation of the request
 * @param time Seconds of the evaluation
 */
static void box_mesh_graph_accept(
    ecs_world_t *world,
    box_mesh_graphs_t *g,
    box_mg_record_t *r,
    ecs_entity_t output,
    const box_mg_plan_t *plan,
    const int32_t *nodes,
    int32_t levels,
    int32_t generation,
    float time)
{
    box_mg_output_t *out = ecs_map_get_deref(&g->outputs, box_mg_output_t, output);
    box_mg_value_t *values[BOX_LOD_LEVELS_MAX];
    uint64_t hashes[BOX_LOD_LEVELS_MAX];
    int32_t l;
    for (l = 0; l < levels; l ++) {
        const box_mg_node_t *node = ecs_vec_get_t(&plan->nodes, box_mg_node_t, nodes[l]);
        values[l] = node->value;
        hashes[l] = node->hash;
    }

    bool changed = !box_mesh_graph_output_has(out, hashes, levels);
    r->delivered = generation;
    if (changed) {
        box_mesh_graph_deliver(world, g, output, values, hashes, levels);
    }

    box_mesh_graph_status_mesh(world, r, values, levels, changed, time);
    if (r->output == output && generation == r->submitted && !r->dirty) {
        box_mesh_graph_status(world, r, LoadReady, NULL);
    }
}

/** Accept the levels an output has delivered already for a record whose graph did not change
 * them.
 *
 * @param world The world or a stage
 * @param r The record
 * @param out The output, with its values
 * @param levels Levels of detail of the record
 * @param generation Generation of the request
 */
static void box_mesh_graph_accept_delivered(
    ecs_world_t *world,
    box_mg_record_t *r,
    const box_mg_output_t *out,
    int32_t levels,
    int32_t generation)
{
    box_mg_value_t *values[BOX_LOD_LEVELS_MAX] = { out->value };
    int32_t l;
    r->delivered = generation;
    for (l = 1; l < levels; l ++) {
        values[l] = out->lods[l];
    }

    box_mesh_graph_status_mesh(world, r, values, levels, false, 0.0f);

    if (generation == r->submitted) {
        box_mesh_graph_status(world, r, LoadReady, NULL);
    }
}

/** Evaluate the component of a plan of a job on a worker.
 *
 * @param ctx The job
 */
static void box_mesh_graph_work(
    void *ctx)
{
    box_mg_job_t *job = ctx;
    ecs_time_t start = {0};
    ecs_time_measure(&start);
    box_mg_plan_eval(job->plan, job->component);
    job->time = ecs_time_measure(&start);
}

/** Cache the values of the component of a job and deliver the meshes of its targets on the
 * main thread; a record changed while it was in flight builds again.
 *
 * @param world The world
 * @param ctx The job
 */
static void box_mesh_graph_complete(
    ecs_world_t *world,
    void *ctx)
{
    box_mg_job_t *job = ctx;
    box_mg_plan_t *plan = job->plan;
    box_mesh_graphs_t *g = box_mesh_graphs_get(world);
    int32_t i, count = ecs_vec_count(&plan->targets);
    if (!g) {
        goto done;
    }

    box_mg_plan_cache(world, g, plan, job->component);
    for (i = 0; i < count; i ++) {
        const box_mg_target_t *t = ecs_vec_get_t(&plan->targets, box_mg_target_t, i);
        const box_mg_node_t *failed = NULL;
        int32_t l;
        if (t->component != job->component || t->dropped) {
            continue;
        }

        for (l = 0; l < t->levels && !failed; l ++) {
            const box_mg_node_t *node = ecs_vec_get_t(&plan->nodes, box_mg_node_t,
                t->nodes[l]);
            failed = node->value ? NULL : node;
        }

        box_mg_record_t *r = ecs_map_get_deref(&g->records, box_mg_record_t, t->entity);
        if (r && r->flight == plan && r->flight_target == i) {
            r->flight = NULL;
            if (r->dirty) {
                box_mesh_graph_queue(g, r);
            }
        }

        if (!r || !ecs_is_alive(world, t->entity) || t->generation <= r->delivered) {
            continue;
        }

        if (!failed) {
            box_mesh_graph_accept(world, g, r, t->output, plan, t->nodes, t->levels,
                t->generation, (float)job->time);
        } else if (t->generation == r->submitted && !r->dirty) {
            const char *error = failed->error ? failed->error : "an output has no value";
            ecs_err("%s", error);
            box_mesh_graph_status(world, r, LoadFailed, error);
        }
    }

done:
    return;
}

/** Drop a reference to a plan of a frame, freeing it with the last.
 *
 * @param plan The plan
 */
static void box_mesh_graph_plan_release(
    box_mg_plan_t *plan)
{
    if (!-- plan->jobs) {
        box_mg_plan_fini(plan);
        ecs_os_free(plan);
    }
}

/** Free a job, and its plan with the last job of the plan.
 *
 * @param ctx The job
 */
static void box_mesh_graph_free(
    void *ctx)
{
    box_mg_job_t *job = ctx;
    box_mesh_graph_plan_release(job->plan);
    ecs_os_free(job);
}

/** Fail the build of a record.
 *
 * @param world The world or a stage
 * @param r The record
 * @param error Why it failed
 */
static void box_mesh_graph_fail(
    ecs_world_t *world,
    box_mg_record_t *r,
    const char *error)
{
    r->submitted ++;
    ecs_err("%s", error);
    box_mesh_graph_status(world, r, LoadFailed, error);
}

/** Build the plan of a record into the shared plan of the frame.
 *
 * @param world The world or a stage
 * @param g The state
 * @param plan The plan of the frame
 * @param r The record
 */
static void box_mesh_graph_build_record(
    ecs_world_t *world,
    box_mesh_graphs_t *g,
    box_mg_plan_t *plan,
    box_mg_record_t *r)
{
    const MeshGraph *graph = ecs_get(world, r->entity, MeshGraph);
    char *name = ecs_get_path(world, r->entity);
    char *error = NULL;
    int32_t nodes[BOX_LOD_LEVELS_MAX] = {-1, -1, -1, -1};
    int32_t levels = r->levels > 1 ? r->levels : 1, l;
    bool wait = !r->waiting;
    r->dirty = false;
    r->waiting = false;
    r->held = false;
    box_mesh_graph_unreach(g, r);
    box_mg_walk_t rc = BOX_MG_WALK_ERROR;
    if (!graph->output) {
        error = flecs_asprintf("mesh graph '%s': no output node", name);
    } else {
        rc = box_mg_plan_walk(world, g, plan, name, graph->output, wait, 0, levels,
            &r->reached, nodes, &error);
    }

    box_mesh_graph_reach(g, r);
    if (rc == BOX_MG_WALK_WAIT || rc == BOX_MG_WALK_HOLD) {
        r->waiting = rc == BOX_MG_WALK_WAIT;
        r->held = rc == BOX_MG_WALK_HOLD;
        if (r->waiting) {
            box_mesh_graph_queue(g, r);
        }

        box_mesh_graph_status(world, r, LoadPending, NULL);
        goto done;
    }

    for (l = 0; l < levels && rc == BOX_MG_WALK_OK; l ++) {
        const box_mg_node_t *node = ecs_vec_get_t(&plan->nodes, box_mg_node_t, nodes[l]);
        if (node->type != MeshValueMesh) {
            char *output = ecs_get_path(world, graph->output);
            error = flecs_asprintf("mesh graph '%s': output '%s' outputs %s, not a Mesh", name,
                output, box_mg_type_name(node->type));
            ecs_os_free(output);
            rc = BOX_MG_WALK_ERROR;
        }
    }

    if (rc != BOX_MG_WALK_OK) {
        box_mesh_graph_fail(world, r, error);
        goto done;
    }

    box_mg_output_t *out = box_mesh_graph_output(g, graph->output);
    int32_t generation = ++ r->submitted;
    uint64_t hashes[BOX_LOD_LEVELS_MAX];
    bool ready = true;
    for (l = 0; l < levels; l ++) {
        const box_mg_node_t *node = ecs_vec_get_t(&plan->nodes, box_mg_node_t, nodes[l]);
        hashes[l] = node->hash;
        ready = ready && node->value;
    }

    bool same = box_mesh_graph_output_has(out, hashes, levels);
    if (same || ready) {
        if (same && !ready) {
            box_mesh_graph_accept_delivered(world, r, out, levels, generation);
        } else {
            box_mesh_graph_accept(world, g, r, graph->output, plan, nodes, levels, generation,
                0.0f);
        }
    } else {
        box_mg_target_t target = {
            .entity = r->entity, .output = graph->output, .levels = levels,
            .generation = generation
        };
        for (l = 0; l < levels; l ++) {
            target.nodes[l] = nodes[l];
            box_mg_plan_need(plan, nodes[l]);
        }

        r->flight = plan;
        r->flight_target = ecs_vec_count(&plan->targets);
        *ecs_vec_append_t(NULL, &plan->targets, box_mg_target_t) = target;
        box_mesh_graph_status(world, r, LoadPending, NULL);
    }

done:
    ecs_os_free(error);
    ecs_os_free(name);
}

/** Forget the plan in flight of the records of a component of a plan that was not submitted.
 *
 * @param g The state
 * @param plan The plan
 * @param component The component
 */
static void box_mesh_graph_unsubmit(
    box_mesh_graphs_t *g,
    box_mg_plan_t *plan,
    int32_t component)
{
    int32_t i, count = ecs_vec_count(&plan->targets);
    for (i = 0; i < count; i ++) {
        const box_mg_target_t *t = ecs_vec_get_t(&plan->targets, box_mg_target_t, i);
        box_mg_record_t *r = ecs_map_get_deref(&g->records, box_mg_record_t, t->entity);
        if (t->component == component && r && r->flight == plan) {
            r->flight = NULL;
        }
    }
}

/** Submit a job for each connected component of the plan of a frame, so independent graphs
 * evaluate on separate workers, or free the plan when no target needs an evaluation.
 *
 * @param world The world or a stage
 * @param g The state
 * @param plan The plan, the jobs take it
 */
static void box_mesh_graph_submit(
    ecs_world_t *world,
    box_mesh_graphs_t *g,
    box_mg_plan_t *plan)
{
    int32_t c, components = 0;
    if (ecs_vec_count(&plan->targets)) {
        components = box_mg_plan_partition(plan);
    }

    plan->jobs = components + 1;
    for (c = 0; c < components; c ++) {
        box_mg_job_t *job = ecs_os_calloc_t(box_mg_job_t);
        job->plan = plan;
        job->component = c;
        g->stats.jobs ++;
        if (box_job_submit(world, &(box_job_desc_t){
            .work = box_mesh_graph_work,
            .complete = box_mesh_graph_complete,
            .ctx_free = box_mesh_graph_free,
            .ctx = job,
            .group = g->jobs
        })) {
            box_mesh_graph_unsubmit(g, plan, c);
            box_mesh_graph_free(job);
        }
    }

    box_mesh_graph_plan_release(plan);
}

void box_mesh_graphs_build(
    ecs_world_t *world,
    box_mesh_graphs_t *g)
{
    ecs_vec_t build = g->dirty;
    int32_t i, count = ecs_vec_count(&build);
    ecs_vec_init_t(NULL, &g->dirty, ecs_entity_t, 0);
    if (!count) {
        goto done;
    }

    box_mg_plan_t *plan = ecs_os_malloc_t(box_mg_plan_t);
    box_mg_plan_init(plan);
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&build, ecs_entity_t, i);
        box_mg_record_t *r = ecs_map_get_deref(&g->records, box_mg_record_t, e);
        if (!r) {
            continue;
        }

        r->queued = false;
        if (r->flight || !(r->dirty || r->waiting)) {
            continue;
        }

        if (!ecs_is_alive(world, e) || !ecs_owns(world, e, MeshGraph)) {
            r->dirty = r->waiting = r->held = false;
            continue;
        }

        box_mesh_graph_build_record(world, g, plan, r);
    }

    box_mg_cache_trim(world, g);
    box_mesh_graph_submit(world, g, plan);
done:
    ecs_vec_fini_t(NULL, &build, ecs_entity_t);
}

box_mg_value_t* box_mesh_graph_evaluate(
    ecs_world_t *world,
    ecs_entity_t node,
    char **error)
{
    return box_mesh_graph_evaluate_level(world, node, 0, error);
}

box_mg_value_t* box_mesh_graph_evaluate_level(
    ecs_world_t *world,
    ecs_entity_t node,
    int32_t level,
    char **error)
{
    box_mesh_graphs_t *g = box_mesh_graphs_get(world);
    box_mg_value_t *result = NULL;
    char *problem = NULL;
    int32_t index = -1;
    box_mg_plan_t plan;
    if (!g) {
        problem = ecs_os_strdup("box.mesh is not imported");
        goto done;
    }

    char *name = ecs_is_alive(world, node) ? ecs_get_path(world, node) : ecs_os_strdup("0");
    box_mg_plan_init(&plan);
    box_mg_walk_t rc = box_mg_plan_walk(world, g, &plan, name, node, false,
        level > 0 ? level : 0, 1, NULL, &index, &problem);
    if (rc == BOX_MG_WALK_HOLD) {
        problem = flecs_asprintf("mesh graph '%s': a source is loading", name);
    } else if (rc == BOX_MG_WALK_OK) {
        box_mg_plan_need(&plan, index);
        box_mg_plan_eval(&plan, -1);
        box_mg_plan_cache(world, g, &plan, -1);
        const box_mg_node_t *n = ecs_vec_get_t(&plan.nodes, box_mg_node_t, index);
        result = box_mg_value_keep(n->value);
        problem = result ? NULL : ecs_os_strdup(n->error);
    }

    box_mg_plan_fini(&plan);
    ecs_os_free(name);
done:
    if (error) {
        *error = problem;
    } else {
        ecs_os_free(problem);
    }

    return result;
}

void box_mesh_graph_stats(
    const ecs_world_t *world,
    box_mesh_graph_stats_t *stats)
{
    const box_mesh_graphs_t *g = box_mesh_graphs_get(world);
    ecs_os_memset_t(stats, 0, box_mesh_graph_stats_t);
    if (g) {
        *stats = g->stats;
        stats->bytes = g->cache_bytes;
    }
}
