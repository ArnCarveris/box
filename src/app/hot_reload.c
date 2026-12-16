/**
 * @file app/hot_reload.c
 * @brief Reloads a managed script with HotReload, or a script it includes, when its file
 * changed on disk and its code has no changes that are not saved.
 */

#include "app.h"
#include "watch.h"
#include "script_load.inl"

/** The scripts hot reload watches */
typedef struct box_hot_reload_t {
    int32_t kind;               /**< Id of the file watch kind of the scripts */
    ecs_entity_t included_by;   /**< The relationship of an included script to its includer */
    ecs_vec_t watched;          /**< ecs_entity_t, the scripts whose files are watched */
    ecs_vec_t changed;          /**< ecs_entity_t, the scripts whose file changed */
    bool dirty;                 /**< The scripts to watch are found again before the next frame */
} box_hot_reload_t;

/** Singleton that holds the hot reload of a world */
typedef struct HotReloadState {
    box_hot_reload_t *state;    /**< The state */
} HotReloadState;

static ECS_COMPONENT_DECLARE(HotReloadState);

ECS_TAG_DECLARE(HotReload);

/** Free the hot reload of a world.
 *
 * @param ptr The state
 */
static void box_hot_reload_free(
    void *ptr)
{
    box_hot_reload_t *h = ptr;
    ecs_vec_fini_t(NULL, &h->watched, ecs_entity_t);
    ecs_vec_fini_t(NULL, &h->changed, ecs_entity_t);
    ecs_os_free(h);
}

/** Whether a list of entities has an entity.
 *
 * @param list The list
 * @param e The entity
 * @return Whether the list has it
 */
static bool box_hot_reload_has(
    const ecs_vec_t *list,
    ecs_entity_t e)
{
    const ecs_entity_t *entities = ecs_vec_first(list);
    bool result = false;
    int32_t i;
    for (i = 0; i < ecs_vec_count(list) && !result; i ++) {
        result = entities[i] == e;
    }

    return result;
}

/** Queue a script whose file changed, see box_file_changed_t.
 *
 * @param world The world
 * @param ctx The state
 * @param owner The script
 */
static void box_hot_reload_changed(
    ecs_world_t *world,
    void *ctx,
    ecs_entity_t owner)
{
    box_hot_reload_t *h = ctx;
    (void)world;
    if (!box_hot_reload_has(&h->changed, owner)) {
        ecs_vec_append_t(NULL, &h->changed, ecs_entity_t)[0] = owner;
    }
}

/** Find the scripts to watch again when a script or HotReload changed.
 *
 * @param it The iterator of the observer
 */
static void BoxHotReloadDirty(
    ecs_iter_t *it)
{
    box_hot_reload_t *h = it->ctx;
    if (!box_types_fini(it->world)) {
        h->dirty = true;
    }
}

/** Watch the file of a script and the files of the scripts it includes.
 *
 * @param world The world
 * @param h The state
 * @param script The script
 */
static void box_hot_reload_watch(
    ecs_world_t *world,
    box_hot_reload_t *h,
    ecs_entity_t script)
{
    ecs_vec_t todo;
    ecs_vec_init_t(NULL, &todo, ecs_entity_t, 0);
    ecs_vec_append_t(NULL, &todo, ecs_entity_t)[0] = script;
    while (ecs_vec_count(&todo)) {
        ecs_entity_t e = ecs_vec_last_t(&todo, ecs_entity_t)[0];
        ecs_vec_remove_last(&todo);
        if (box_hot_reload_has(&h->watched, e)) {
            continue;
        }

        ecs_vec_append_t(NULL, &h->watched, ecs_entity_t)[0] = e;
        const EcsScript *s = ecs_get(world, e, EcsScript);
        if (s && s->filename) {
            box_file_stamp_t stamp;
            box_file_stamp(s->filename, &stamp);
            box_file_watch_add(world, h->kind, e, s->filename, &stamp);
        }

        if (!h->included_by) {
            continue;
        }

        ecs_iter_t it = ecs_each_id(world, ecs_pair(h->included_by, e));
        while (ecs_each_next(&it)) {
            int32_t i;
            for (i = 0; i < it.count; i ++) {
                ecs_vec_append_t(NULL, &todo, ecs_entity_t)[0] = it.entities[i];
            }
        }
    }

    ecs_vec_fini_t(NULL, &todo, ecs_entity_t);
}

/** Watch the files of the scripts with HotReload and of the scripts they include, in place of
 * the files watched before.
 *
 * @param world The world
 * @param h The state
 */
static void box_hot_reload_find(
    ecs_world_t *world,
    box_hot_reload_t *h)
{
    const ecs_entity_t *watched = ecs_vec_first(&h->watched);
    int32_t i;
    for (i = 0; i < ecs_vec_count(&h->watched); i ++) {
        box_file_watch_clear(world, h->kind, watched[i]);
    }

    ecs_vec_clear(&h->watched);
    if (!h->included_by) {
        h->included_by = ecs_lookup(world, "flecs.script.ScriptIncludedBy");
    }

    ecs_iter_t it = ecs_each_id(world, HotReload);
    while (ecs_each_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            box_hot_reload_watch(world, h, it.entities[i]);
        }
    }

    h->dirty = false;
}

/** Whether the content of the file of a script parses, else warn that it is not reloaded.
 *
 * @param world The world
 * @param e The script
 * @param s The script component
 * @param disk The content of the file
 * @return Whether the content parses
 */
static bool box_hot_reload_parses(
    ecs_world_t *world,
    ecs_entity_t e,
    const EcsScript *s,
    const char *disk)
{
    ecs_script_eval_result_t result = {0};
    ecs_script_eval_desc_t desc = { .skip_unknown = s->skip_unknown, .ir = s->ir };
    ecs_script_t *parsed = ecs_script_parse(world, ecs_get_name(world, e), disk, &desc, &result);
    if (parsed) {
        ecs_script_free(parsed);
    } else {
        ecs_warn("not reloading script '%s', it does not parse: %s", s->filename,
            result.error ? result.error : "");
    }

    ecs_os_free(result.error);

    return parsed != NULL;
}

/** Reload a script from its file when the file differs from the code the script was loaded or
 * saved with, parses, and the script has no changes that are not saved.
 *
 * @param world The world
 * @param e The script
 */
static void box_hot_reload_script(
    ecs_world_t *world,
    ecs_entity_t e)
{
    const EcsScript *s = ecs_is_alive(world, e) ? ecs_get(world, e, EcsScript) : NULL;
    const char *saved = s && s->saved_code ? s->saved_code : "";
    char *disk = NULL;
    if (!s || !s->filename || ecs_os_strcmp(s->code ? s->code : "", saved)) {
        goto done;
    }

    disk = box_file_read(s->filename, 0, NULL);
    char *expanded = box_template_expand(disk);
    if (expanded) {
        ecs_os_free(disk);
        disk = expanded;
    }

    if (disk && ecs_os_strcmp(disk, saved) && box_hot_reload_parses(world, e, s, disk)) {
        ecs_trace("reloading script '%s', its file changed", s->filename);
        if (!ecs_script_reload(world, e, disk)) {
            ecs_os_strset(&ecs_ensure(world, e, EcsScript)->saved_code, disk);
        }
    }

done:
    ecs_os_free(disk);
}

/** Reload the scripts whose file changed, after finding the scripts to watch again when they
 * changed.
 *
 * @param it The iterator of the system
 */
static void BoxHotReload(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_hot_reload_t *h = it->ctx;
    int32_t i;
    if (h->dirty) {
        box_hot_reload_find(world, h);
    }

    if (!ecs_vec_count(&h->changed)) {
        goto done;
    }

    ecs_vec_t changed = h->changed;
    ecs_vec_init_t(NULL, &h->changed, ecs_entity_t, 0);
    for (i = 0; i < ecs_vec_count(&changed); i ++) {
        box_hot_reload_script(world, ecs_vec_get_t(&changed, ecs_entity_t, i)[0]);
    }

    ecs_vec_fini_t(NULL, &changed, ecs_entity_t);
done:
    return;
}

void box_hot_reload_init(
    ecs_world_t *world)
{
    ECS_TAG_DEFINE(world, HotReload);
    ECS_COMPONENT_DEFINE(world, HotReloadState);
    box_state_hooks(world, HotReloadState, box_hot_reload_free);

    box_hot_reload_t *h = ecs_os_calloc_t(box_hot_reload_t);
    ecs_vec_init_t(NULL, &h->watched, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &h->changed, ecs_entity_t, 0);
    h->kind = box_file_watch_kind(world, "script", box_hot_reload_changed, h);
    ecs_singleton_ensure(world, HotReloadState)->state = h;

    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(EcsScript) }},
        .events = { EcsOnSet, EcsOnRemove },
        .callback = BoxHotReloadDirty,
        .ctx = h
    });

    ecs_observer(world, {
        .query.terms = {{ .id = HotReload }},
        .events = { EcsOnAdd, EcsOnRemove },
        .callback = BoxHotReloadDirty,
        .ctx = h
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "HotReloadScripts" }),
        .phase = EcsPreFrame,
        .run = BoxHotReload,
        .ctx = h,
        .immediate = true
    });
}
