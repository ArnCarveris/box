/**
 * @file streaming/worker.c
 * @brief A world of its own that evaluates streamed files on a thread, and the copy of its
 * entities into the main world (streaming/worker.h).
 *
 * The world is created on the main thread, as importing the modules writes the ids of their
 * components, which are global. After that the thread and the main thread take turns: the main
 * thread reads the world only once it joined the thread.
 *
 * What is copied is the result of the script, not the script: the shapes with the poses the
 * layout gave them, on the bases (materials) the main world has too. Templates, layout rules
 * and what the engine derives are left out.
 */

#include "worker.h"
#include "../geometry/mesh_cache.h"
#include "../jobs/jobs.h"
#include "../spatial/layout.h"
#include "../app/watch.h"
#include <string.h>

/** Milliseconds of a frame the copy takes */
#define BOX_STREAMING_WORKER_MS (8.0)

/** Deepest type nesting whose entity members are mapped */
#define BOX_STREAMING_TYPE_DEPTH (16)

/** Deepest chain of bases of an entity */
#define BOX_STREAMING_BASE_DEPTH (16)

/** Most components copied onto an entity */
#define BOX_STREAMING_ENTITY_IDS (48)

/** Layout passes after the script, as an array in an array is made by the second */
#define BOX_STREAMING_LAYOUT_PASSES (3)

/** What the worker does */
typedef enum box_streaming_stage_t {
    BoxStreamingIdle,       /**< Nothing, the thread is not running */
    BoxStreamingContext,    /**< The thread loads a context */
    BoxStreamingBuild,      /**< The thread evaluates the file */
    BoxStreamingCopy,       /**< The main thread copies the entities */
    BoxStreamingCopied,     /**< Every entity is copied, or the file failed */
    BoxStreamingClean       /**< The thread deletes what it built */
} box_streaming_stage_t;

/** How a component of the worker world is copied */
typedef struct box_streaming_kind_t {
    ecs_entity_t id;            /**< The component in the main world, 0 when it is left out */
    const ecs_type_info_t *ti;  /**< Its type, NULL for a tag */
    bool refs;                  /**< It names entities */
} box_streaming_kind_t;

/** The worker */
struct box_streaming_worker_t {
    ecs_world_t *world;     /**< The worker world */
    ecs_os_thread_t thread; /**< The thread, 0 when it does not run */
    ecs_os_mutex_t lock;    /**< Guards finished */
    bool finished;          /**< The thread is done with its stage */
    box_streaming_stage_t stage; /**< What the worker does */
    ecs_vec_t contexts;     /**< char*, the contexts asked for */
    int32_t prepared;       /**< Contexts of them the thread loaded or loads */
    const char *context;    /**< The context the thread loads */
    char *file;             /**< File asked for, NULL for none */
    ecs_entity_t content;   /**< Entity of the main world the copies go under */
    ecs_entity_t root;      /**< What the file made in the worker world */
    ecs_vec_t plan;         /**< ecs_entity_t to copy, parents first */
    int32_t next;           /**< Entity of the plan to copy next */
    ecs_map_t map;          /**< Entity of the worker world to its copy */
    ecs_map_t kinds;        /**< Component to its index in kind + 1 */
    ecs_vec_t kind;         /**< box_streaming_kind_t */
    ecs_vec_t meshes;       /**< uint32_t, meshes of the main cache held until the copy is done */
    double thread_ms;       /**< Time of the last stage of the thread */
    double copy_ms;         /**< Time the copy took so far */
    double worst_ms;        /**< Longest time the copy took of a frame */
    double adopt_ms;        /**< Time the meshes took to move */
    int32_t frames;         /**< Frames the copy took so far */
};

/** Prefixes of the components of box that are left out: what the engine derives, and the rules
 * of the layout, whose result is copied */
static const char *const box_streaming_skip[] = {
    "box.render.", "box.jobs.", "box.geometry.ShapeMesh", "box.geometry.ShapeSurface",
    "box.geometry.PathArcCache", "box.spatial.Proxy", "box.spatial.IntrinsicBounds",
    "box.spatial.Resolved", "box.spatial.LayoutOutput", "box.spatial.Array", "box.spatial.Align",
    "box.spatial.Distribute", "box.spatial.Fit", "box.spatial.PrototypeSource",
    "box.transform.WorldTransformVersion", "box.material.Id", "box.particle.Render",
    "box.animation.AnimatorState", NULL
};

/** Load a context into the worker world.
 *
 * shortcut: a context is loaded once, so an edit of its files shows in what the worker builds
 * after a restart; follow box.app.watch when streamed content is edited live
 *
 * @param worker The worker
 */
static void box_streaming_worker_context(
    box_streaming_worker_t *worker)
{
    char *located = box_file_locate(worker->context);

    if (!located) {
        ecs_err("cannot find the context '%s' of streamed content", worker->context);
    } else if (!ecs_lookup_path_w_sep(worker->world, 0, worker->context, "/", "/", false)) {
        ecs_script_init(worker->world, &(ecs_script_desc_t){
            .entity = ecs_new_from_path_w_sep(worker->world, 0, worker->context, "/", "/"),
            .filename = located
        });
    }

    ecs_os_free(located);
}

/** Add an entity and what is under it to the plan. Prefabs, the prototypes of arrays, are left
 * out: their instances get their components.
 *
 * @param worker The worker
 * @param e The entity
 */
static void box_streaming_worker_plan(
    box_streaming_worker_t *worker,
    ecs_entity_t e)
{
    ecs_iter_t it = ecs_children(worker->world, e);

    while (ecs_children_next(&it)) {
        int32_t i;

        for (i = 0; i < it.count; i ++) {
            ecs_entity_t child = it.entities[i];

            if (!ecs_has_id(worker->world, child, EcsPrefab)) {
                *ecs_vec_append_t(NULL, &worker->plan, ecs_entity_t) = child;
                box_streaming_worker_plan(worker, child);
            }
        }
    }
}

/** Evaluate the file, lay its entities out and plan their copy.
 *
 * @param worker The worker
 */
static void box_streaming_worker_build(
    box_streaming_worker_t *worker)
{
    char *path = box_file_locate(worker->file);
    char *text = path ? box_file_read(path, 0, NULL) : NULL;
    int32_t i;

    worker->root = text
        ? box_streaming_script_run(worker->world, 0, worker->file, text, false) : 0;

    for (i = 0; worker->root && i < BOX_STREAMING_LAYOUT_PASSES; i ++) {
        box_spatial_layout_update(worker->world);
    }

    if (worker->root) {
        box_streaming_worker_plan(worker, worker->root);
    }

    ecs_os_free(path);
    ecs_os_free(text);
}

/** Run the stage of the worker on its thread.
 *
 * @param arg The worker
 * @return NULL
 */
static void* box_streaming_worker_run(
    void *arg)
{
    box_streaming_worker_t *worker = arg;
    ecs_time_t start;

    ecs_os_get_time(&start);

    if (worker->stage == BoxStreamingContext) {
        box_streaming_worker_context(worker);
    } else if (worker->stage == BoxStreamingBuild) {
        box_streaming_worker_build(worker);
    } else if (worker->root) {
        ecs_delete(worker->world, worker->root);
    }

    worker->thread_ms = ecs_time_measure(&start) * 1000.0;
    ecs_os_mutex_lock(worker->lock);
    worker->finished = true;
    ecs_os_mutex_unlock(worker->lock);

    return NULL;
}

/** Start a stage on the thread.
 *
 * @param worker The worker, its thread not running
 * @param stage The stage
 */
static void box_streaming_worker_start(
    box_streaming_worker_t *worker,
    box_streaming_stage_t stage)
{
    worker->stage = stage;
    worker->finished = false;
    worker->thread = ecs_os_thread_new(box_streaming_worker_run, worker);
}

/** Join the thread when it is done with its stage.
 *
 * @param worker The worker
 * @return Whether the thread does not run
 */
static bool box_streaming_worker_joined(
    box_streaming_worker_t *worker)
{
    bool finished;

    ecs_os_mutex_lock(worker->lock);
    finished = worker->finished;
    ecs_os_mutex_unlock(worker->lock);

    if (worker->thread && finished) {
        ecs_os_thread_join(worker->thread);
        worker->thread = 0;
    }

    return !worker->thread;
}

/** Check whether the values of a type name entities.
 *
 * @param world The world
 * @param type The type
 * @param depth Type levels above this one
 * @return Whether they do
 */
static bool box_streaming_type_refs(
    const ecs_world_t *world,
    ecs_entity_t type,
    int32_t depth)
{
    const EcsStruct *st = ecs_get(world, type, EcsStruct);
    const EcsArray *arr = ecs_get(world, type, EcsArray);
    const EcsVector *vec = ecs_get(world, type, EcsVector);
    bool result = type == ecs_id(ecs_entity_t);
    int32_t i;

    if (depth < BOX_STREAMING_TYPE_DEPTH) {
        for (i = 0; st && !result && i < ecs_vec_count(&st->members); i ++) {
            result = box_streaming_type_refs(world,
                ecs_vec_get_t(&st->members, ecs_member_t, i)->type, depth + 1);
        }

        result = result || (arr && box_streaming_type_refs(world, arr->type, depth + 1)) ||
            (vec && box_streaming_type_refs(world, vec->type, depth + 1));
    }

    return result;
}

/** Get how a component is copied.
 *
 * @param world The main world
 * @param worker The worker
 * @param id The component in the worker world
 * @return How it is copied, valid until the next call
 */
static const box_streaming_kind_t* box_streaming_worker_kind(
    const ecs_world_t *world,
    box_streaming_worker_t *worker,
    ecs_id_t id)
{
    ecs_map_val_t *at = ecs_map_ensure(&worker->kinds, id);

    if (!*at) {
        box_streaming_kind_t *kind = ecs_vec_append_t(NULL, &worker->kind, box_streaming_kind_t);
        char *path = ECS_IS_PAIR(id) ? NULL : ecs_get_path(worker->world, id);
        bool keep = path && !strncmp(path, "box.", 4);
        int32_t i;

        for (i = 0; keep && box_streaming_skip[i]; i ++) {
            keep = strncmp(path, box_streaming_skip[i], strlen(box_streaming_skip[i])) != 0;
        }

        *kind = (box_streaming_kind_t){ .id = keep ? ecs_lookup(world, path) : 0 };

        if (kind->id) {
            kind->ti = ecs_get_type_info(world, kind->id);
            kind->refs = kind->ti && box_streaming_type_refs(world, kind->id, 0);
        }

        *at = (ecs_map_val_t)ecs_vec_count(&worker->kind);
        ecs_os_free(path);
    }

    return ecs_vec_get_t(&worker->kind, box_streaming_kind_t, (int32_t)*at - 1);
}

/** Check whether an entity of the worker world is part of its content.
 *
 * @param worker The worker
 * @param e The entity, 0 or not alive when it is none
 * @return Whether it is
 */
static bool box_streaming_worker_owns(
    const box_streaming_worker_t *worker,
    ecs_entity_t e)
{
    while (e && e != worker->root) {
        e = ecs_is_alive(worker->world, e) ? ecs_get_parent(worker->world, e) : 0;
    }

    return e != 0;
}

/** Get the entity of the main world that stands for one of the worker world, and make it when it
 * is content that was not copied yet, under the copy of its parent.
 *
 * @param world The main world
 * @param worker The worker
 * @param e The entity in the worker world
 * @return The entity in the main world, 0 when it has none
 */
static ecs_entity_t box_streaming_worker_entity(
    ecs_world_t *world,
    box_streaming_worker_t *worker,
    ecs_entity_t e)
{
    ecs_map_val_t *mapped = e ? ecs_map_get(&worker->map, e) : NULL;
    ecs_entity_t result = 0;

    if (mapped) {
        result = (ecs_entity_t)*mapped;
    } else if (box_streaming_worker_owns(worker, e)) {
        ecs_entity_t parent = box_streaming_worker_entity(world, worker,
            ecs_get_parent(worker->world, e));
        result = ecs_new_w_parent(world, parent, ecs_get_name(worker->world, e));
        ecs_map_insert(&worker->map, e, result);
    } else if (e && ecs_is_alive(worker->world, e)) {
        char *path = ecs_get_path(worker->world, e);
        result = ecs_lookup(world, path);
        ecs_map_insert(&worker->map, e, result);
        ecs_os_free(path);
    }

    return result;
}

/** Map the entities a value names to those of the main world.
 *
 * @param world The main world
 * @param worker The worker
 * @param type The type of the value
 * @param ptr The value
 * @param depth Type levels above this one
 */
static void box_streaming_worker_remap(
    ecs_world_t *world,
    box_streaming_worker_t *worker,
    ecs_entity_t type,
    void *ptr,
    int32_t depth)
{
    const EcsStruct *st = ecs_get(world, type, EcsStruct);
    const EcsArray *arr = ecs_get(world, type, EcsArray);
    const EcsVector *vec = ecs_get(world, type, EcsVector);
    int32_t i, k;

    if (type == ecs_id(ecs_entity_t)) {
        ecs_entity_t *e = ptr;
        *e = box_streaming_worker_entity(world, worker, *e);
    } else if (depth < BOX_STREAMING_TYPE_DEPTH && st) {
        for (i = 0; i < ecs_vec_count(&st->members); i ++) {
            const ecs_member_t *member = ecs_vec_get_t(&st->members, ecs_member_t, i);
            const ecs_type_info_t *ti = ecs_get_type_info(world, member->type);
            int32_t count = member->count > 1 ? member->count : 1;

            for (k = 0; ti && k < count; k ++) {
                box_streaming_worker_remap(world, worker, member->type,
                    ECS_OFFSET(ptr, member->offset + k * ti->size), depth + 1);
            }
        }
    } else if (depth < BOX_STREAMING_TYPE_DEPTH && (arr || vec)) {
        ecs_entity_t elem = arr ? arr->type : vec->type;
        const ecs_type_info_t *ti = ecs_get_type_info(world, elem);
        const ecs_vec_t *v = vec ? ptr : NULL;
        void *first = arr ? ptr : ecs_vec_first(v);
        int32_t count = arr ? arr->count : ecs_vec_count(v);

        for (k = 0; ti && first && k < count; k ++) {
            box_streaming_worker_remap(world, worker, elem, ECS_OFFSET(first, k * ti->size),
                depth + 1);
        }
    }
}

/** Collect what an entity gets: its components, those of the prefabs of the content it is an
 * instance of, and the bases the main world has.
 *
 * shortcut: only a Box gets the size a Fit gave it; copy the scale of the ShapeMesh when other
 * shapes with a Fit are streamed.
 *
 * @param world The main world
 * @param worker The worker
 * @param e The entity or a base of it, in the worker world
 * @param depth Bases above this one
 * @param add Receives the tags and bases, room for BOX_STREAMING_ENTITY_IDS
 * @param set Receives the values, room for BOX_STREAMING_ENTITY_IDS, in the worker world
 * @param counts Number of ids in add and of values in set
 */
static void box_streaming_worker_collect(
    ecs_world_t *world,
    box_streaming_worker_t *worker,
    ecs_entity_t e,
    int32_t depth,
    ecs_id_t *add,
    ecs_value_t *set,
    int32_t *counts)
{
    const ecs_type_t *type = ecs_get_type(worker->world, e);
    bool manual = ecs_has_id(worker->world, e, ManualTransform);
    int32_t i, k;

    for (i = 0; type && i < type->count; i ++) {
        ecs_id_t id = type->array[i];

        if (ECS_IS_PAIR(id) && ECS_PAIR_FIRST(id) == EcsIsA) {
            ecs_entity_t base = ecs_pair_second(worker->world, id);

            if (ecs_has_id(worker->world, base, ArrayPrototype) ||
                box_streaming_worker_owns(worker, base))
            {
                if (depth < BOX_STREAMING_BASE_DEPTH) {
                    box_streaming_worker_collect(world, worker, base, depth + 1, add, set, counts);
                }
            } else {
                base = box_streaming_worker_entity(world, worker, base);

                if (base && counts[0] < BOX_STREAMING_ENTITY_IDS) {
                    add[counts[0] ++] = ecs_isa(base);
                }
            }
        } else if (!ECS_IS_PAIR(id) && (id != ecs_id(WorldTransform) || manual)) {
            const box_streaming_kind_t *kind = box_streaming_worker_kind(world, worker, id);
            bool seen = !kind->id;

            for (k = 0; !seen && k < counts[1]; k ++) {
                seen = set[k].type == kind->id;
            }

            if (!seen && kind->ti && counts[1] < BOX_STREAMING_ENTITY_IDS) {
                const void *fitted = id == ecs_id(Box)
                    ? ecs_get(worker->world, e, ResolvedBox) : NULL;
                set[counts[1] ++] = (ecs_value_t){
                    .type = kind->id,
                    .ptr = ECS_CONST_CAST(void*,
                        fitted ? fitted : ecs_get_id(worker->world, e, id))
                };
            } else if (!seen && counts[0] < BOX_STREAMING_ENTITY_IDS) {
                add[counts[0] ++] = kind->id;
            }
        }
    }
}

/** Copy an entity of the plan: everything it has is added at once, then its values are set.
 *
 * @param world The main world
 * @param stage A stage of it, which queues what the entity gets so that it moves tables once
 * @param worker The worker
 * @param e The entity in the worker world
 */
static void box_streaming_worker_copy(
    ecs_world_t *world,
    ecs_world_t *stage,
    box_streaming_worker_t *worker,
    ecs_entity_t e)
{
    ecs_id_t add[BOX_STREAMING_ENTITY_IDS];
    ecs_value_t set[BOX_STREAMING_ENTITY_IDS];
    void *copies[BOX_STREAMING_ENTITY_IDS] = {0};
    int32_t counts[2] = {0};
    ecs_entity_t copy = box_streaming_worker_entity(world, worker, e);
    int32_t i;

    box_streaming_worker_collect(world, worker, e, 0, add, set, counts);

    for (i = 0; i < counts[1]; i ++) {
        const ecs_type_info_t *ti = ecs_get_type_info(world, set[i].type);

        if (box_streaming_worker_kind(world, worker, set[i].type)->refs) {
            copies[i] = ecs_os_calloc(ti->size);

            if (ti->hooks.ctor) {
                ti->hooks.ctor(copies[i], 1, ti);
            }

            if (ti->hooks.copy) {
                ti->hooks.copy(copies[i], set[i].ptr, 1, ti);
            } else {
                ecs_os_memcpy(copies[i], set[i].ptr, ti->size);
            }

            box_streaming_worker_remap(world, worker, set[i].type, copies[i], 0);
            set[i].ptr = copies[i];
        }
    }

    for (i = 0; i < counts[0]; i ++) {
        ecs_add_id(stage, copy, add[i]);
    }

    for (i = 0; i < counts[1]; i ++) {
        const ecs_type_info_t *ti = ecs_get_type_info(world, set[i].type);
        ecs_set_id(stage, copy, set[i].type, (size_t)ti->size, set[i].ptr);
    }

    ecs_merge(stage);

    for (i = 0; i < counts[1]; i ++) {
        const ecs_type_info_t *ti = ecs_get_type_info(world, set[i].type);

        if (copies[i] && ti->hooks.dtor) {
            ti->hooks.dtor(copies[i], 1, ti);
        }

        ecs_os_free(copies[i]);
    }
}

/** Copy entities until the budget of the frame is spent. The meshes come first, so that the
 * shapes find them.
 *
 * @param world The main world
 * @param worker The worker
 */
static void box_streaming_worker_copy_frame(
    ecs_world_t *world,
    box_streaming_worker_t *worker)
{
    int32_t count = ecs_vec_count(&worker->plan);
    ecs_world_t *stage = ecs_stage_new(world);
    double spent = 0;
    ecs_time_t start;

    ecs_os_get_time(&start);

    if (!worker->next) {
        ecs_time_t adopt = start;
        ecs_map_insert(&worker->map, worker->root, worker->content);
        box_mesh_cache_adopt(box_mesh_cache_of(world), box_mesh_cache_of(worker->world),
            &worker->meshes);
        worker->adopt_ms = ecs_time_measure(&adopt) * 1000.0;
    }

    while (worker->next < count && spent < BOX_STREAMING_WORKER_MS) {
        ecs_time_t now = start;
        box_streaming_worker_copy(world, stage, worker,
            *ecs_vec_get_t(&worker->plan, ecs_entity_t, worker->next));
        worker->next ++;
        spent = ecs_time_measure(&now) * 1000.0;
    }

    ecs_stage_free(stage);
    worker->copy_ms += spent;
    worker->worst_ms = spent > worker->worst_ms ? spent : worker->worst_ms;
    worker->frames ++;

    if (worker->next >= count) {
        ecs_trace("streamed '%s' from the worker world: %d entities, %d meshes; thread %.0f ms, "
            "copy %.0f ms in %d frames, at most %.1f ms, meshes %.1f ms", worker->file, count,
            ecs_vec_count(&worker->meshes), worker->thread_ms, worker->copy_ms, worker->frames,
            worker->worst_ms, worker->adopt_ms);
        worker->stage = BoxStreamingCopied;
    }
}

/** Compare the ids of the entities of the box modules in both worlds. The ids of components are
 * global, so a module that gave one another id in the worker world broke the main one.
 *
 * @param world The main world
 * @param other The worker world
 * @param parent The module or scope, in the worker world
 * @return Number of entities whose id differs
 */
static int32_t box_streaming_worker_check(
    const ecs_world_t *world,
    const ecs_world_t *other,
    ecs_entity_t parent)
{
    int32_t result = 0;
    ecs_iter_t it = ecs_children(other, parent);

    while (ecs_children_next(&it)) {
        int32_t i;

        for (i = 0; i < it.count; i ++) {
            char *path = ecs_get_path(other, it.entities[i]);
            ecs_entity_t e = path ? ecs_lookup(world, path) : 0;

            if (ecs_get_name(other, it.entities[i]) && e != it.entities[i]) {
                ecs_warn("'%s' is %u in the main world, %u in the worker world", path,
                    (uint32_t)e, (uint32_t)it.entities[i]);
                result ++;
            }

            ecs_os_free(path);
            result += box_streaming_worker_check(world, other, it.entities[i]);
        }
    }

    return result;
}

box_streaming_worker_t* box_streaming_worker_new(
    ecs_world_t *world)
{
    box_streaming_worker_t *result = NULL;
#ifndef __EMSCRIPTEN__
    ecs_entity_t surface;
    ecs_time_t start;

    ecs_os_get_time(&start);
    result = ecs_os_calloc_t(box_streaming_worker_t);
    result->lock = ecs_os_mutex_new();
    ecs_map_init(&result->map, NULL);
    ecs_map_init(&result->kinds, NULL);
    ecs_vec_init_t(NULL, &result->contexts, char*, 0);
    ecs_vec_init_t(NULL, &result->plan, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &result->kind, box_streaming_kind_t, 0);
    ecs_vec_init_t(NULL, &result->meshes, uint32_t, 0);

    result->world = ecs_init();
    ECS_IMPORT(result->world, Box);
    box_jobs_set_workers(result->world, 0);
    surface = ecs_lookup(result->world, "box.surface.OnSet");

    if (surface) {
        ecs_enable(result->world, surface, false);
    }

    ecs_trace("worker world created in %.0f ms, %d ids differ", ecs_time_measure(&start) * 1000.0,
        box_streaming_worker_check(world, result->world, ecs_lookup(result->world, "box")));
#else
    (void)world;
    (void)box_streaming_worker_check;
#endif

    return result;
}

void box_streaming_worker_prepare(
    box_streaming_worker_t *worker,
    const char *context)
{
    int32_t i, count = ecs_vec_count(&worker->contexts);
    bool known = false;

    for (i = 0; i < count && !known; i ++) {
        known = !strcmp(*ecs_vec_get_t(&worker->contexts, char*, i), context);
    }

    if (!known) {
        *ecs_vec_append_t(NULL, &worker->contexts, char*) = ecs_os_strdup(context);
    }
}

void box_streaming_worker_free(
    box_streaming_worker_t *worker)
{
    int32_t i;

    if (worker) {
        if (worker->thread) {
            ecs_os_thread_join(worker->thread);
        }

        ecs_fini(worker->world);
        ecs_os_mutex_free(worker->lock);
        ecs_map_fini(&worker->map);
        ecs_map_fini(&worker->kinds);
        ecs_vec_fini_t(NULL, &worker->plan, ecs_entity_t);
        ecs_vec_fini_t(NULL, &worker->kind, box_streaming_kind_t);
        ecs_vec_fini_t(NULL, &worker->meshes, uint32_t);

        for (i = 0; i < ecs_vec_count(&worker->contexts); i ++) {
            ecs_os_free(*ecs_vec_get_t(&worker->contexts, char*, i));
        }

        ecs_vec_fini_t(NULL, &worker->contexts, char*);
        ecs_os_free(worker->file);
        ecs_os_free(worker);
    }
}

bool box_streaming_worker_load(
    const ecs_world_t *world,
    box_streaming_worker_t *worker,
    const char *file,
    ecs_entity_t content)
{
    bool building = worker->stage == BoxStreamingBuild;
    bool copying = worker->stage == BoxStreamingCopy || worker->stage == BoxStreamingCopied;
    bool result = !copying &&
        (!worker->content || !ecs_is_alive(world, worker->content)) &&
        (!building || !strcmp(file, worker->file));

    if (result) {
        if (!building) {
            ecs_os_free(worker->file);
            worker->file = ecs_os_strdup(file);
        }

        worker->content = content;
    }

    return result;
}

bool box_streaming_worker_has(
    const box_streaming_worker_t *worker,
    ecs_entity_t content)
{
    return content && worker->content == content;
}

float box_streaming_worker_progress(
    const box_streaming_worker_t *worker,
    bool *failed)
{
    int32_t count = ecs_vec_count(&worker->plan);
    bool copied = worker->stage == BoxStreamingCopied;

    *failed = copied && !worker->root;

    return copied ? 1.0f :
        worker->stage == BoxStreamingCopy ? (float)worker->next / (float)(count + 1) : 0;
}

void box_streaming_worker_done(
    box_streaming_worker_t *worker)
{
    worker->content = 0;
}

void box_streaming_worker_step(
    ecs_world_t *world,
    box_streaming_worker_t *worker)
{
    int32_t i;

    if (!worker || !box_streaming_worker_joined(worker)) {
        goto done;
    }

    if (worker->content && !ecs_is_alive(world, worker->content)) {
        worker->content = 0;
    }

    if (worker->stage == BoxStreamingContext) {
        ecs_trace("worker world loaded '%s' in %.0f ms", worker->context, worker->thread_ms);
        worker->stage = BoxStreamingIdle;
    } else if (worker->stage == BoxStreamingClean) {
        worker->root = 0;
        worker->stage = BoxStreamingIdle;
    } else if (worker->stage == BoxStreamingBuild) {
        worker->stage = worker->root ? BoxStreamingCopy : BoxStreamingCopied;
    }

    if (worker->stage == BoxStreamingIdle && worker->prepared < ecs_vec_count(&worker->contexts)) {
        worker->context = *ecs_vec_get_t(&worker->contexts, char*, worker->prepared);
        worker->prepared ++;
        box_streaming_worker_start(worker, BoxStreamingContext);
    } else if (worker->stage == BoxStreamingIdle && worker->content) {
        ecs_vec_clear(&worker->plan);
        ecs_map_clear(&worker->map);
        worker->next = 0;
        worker->frames = 0;
        worker->copy_ms = 0;
        worker->worst_ms = 0;
        box_streaming_worker_start(worker, BoxStreamingBuild);
    } else if (worker->stage == BoxStreamingCopy && worker->content) {
        box_streaming_worker_copy_frame(world, worker);
    } else if ((worker->stage == BoxStreamingCopy || worker->stage == BoxStreamingCopied) &&
        !worker->content)
    {
        for (i = 0; i < ecs_vec_count(&worker->meshes); i ++) {
            box_mesh_cache_release(box_mesh_cache_of(world),
                *ecs_vec_get_t(&worker->meshes, uint32_t, i));
        }

        ecs_vec_clear(&worker->meshes);
        box_streaming_worker_start(worker, BoxStreamingClean);
    }
done:
    return;
}
