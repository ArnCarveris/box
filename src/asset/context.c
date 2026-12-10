/**
 * @file asset/context.c
 * @brief The context of a script file, the files a scene that includes it loads before it, and
 * the world of the previews that loads files with their context for the previews.
 *
 * The world is created once and kept: a file loads into it as a managed script, the files of
 * another context are unloaded first.
 */

#include "asset.h"
#include <string.h>

/** Levels of folders above a file, and of files that include it, searched for its context */
#define BOX_ASSET_CONTEXT_DEPTH (8)

/** Extension of a script file */
#define BOX_ASSET_CONTEXT_EXT ".flecs"

void box_asset_log_start(
    ecs_vec_t *errors)
{
    ecs_vec_init_t(NULL, errors, char*, 0);
    ecs_log_start_collect_errors(errors);
    ecs_log_start_capture(true);
}

char* box_asset_log_stop(
    ecs_vec_t *errors)
{
    char *result = ecs_log_stop_capture();
    int32_t i;
    ecs_log_stop_collect_errors();
    if ((!result || !result[0]) && ecs_vec_count(errors)) {
        ecs_os_free(result);
        result = ecs_os_strdup(*ecs_vec_first_t(errors, char*));
    }

    for (i = 0; i < ecs_vec_count(errors); i ++) {
        ecs_os_free(*ecs_vec_get_t(errors, char*, i));
    }

    ecs_vec_fini_t(NULL, errors, char*);

    return result;
}

/** Free the strings of a vector and the vector.
 *
 * @param vec Vector of char*
 */
static void box_asset_strings_free(
    ecs_vec_t *vec)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(vec); i ++) {
        ecs_os_free(*ecs_vec_get_t(vec, char*, i));
    }

    ecs_vec_fini_t(NULL, vec, char*);
}

/** Unload the files the world of the previews loaded, keeping the world.
 *
 * @param ev The world of the previews
 */
static void box_asset_eval_unload(
    box_asset_eval_t *ev)
{
    ecs_vec_t errors;
    int32_t i;
    if (ev->world) {
        box_asset_log_start(&errors);
        for (i = ecs_vec_count(&ev->scripts) - 1; i >= 0; i --) {
            ecs_entity_t s = *ecs_vec_get_t(&ev->scripts, ecs_entity_t, i);
            if (s && ecs_is_alive(ev->world, s)) {
                ecs_delete(ev->world, s);
            }
        }

        ecs_os_free(box_asset_log_stop(&errors));
        ev->fresh = false;
    }

    box_asset_strings_free(&ev->files);
    box_asset_strings_free(&ev->errors);
    ecs_vec_clear(&ev->scripts);
    ecs_vec_init_t(NULL, &ev->files, char*, 0);
    ecs_vec_init_t(NULL, &ev->errors, char*, 0);
    ecs_os_free(ev->host);
    ev->host = NULL;
}

void box_asset_eval_free(
    box_asset_eval_t *ev)
{
    ecs_vec_t errors;
    if (ev->world) {
        box_asset_log_start(&errors);
        ecs_fini(ev->world);
        ecs_os_free(box_asset_log_stop(&errors));
    }

    ev->world = NULL;
    box_asset_eval_unload(ev);
}

/** Free a context.
 *
 * @param ctx The context
 */
static void box_asset_context_free(
    box_asset_context_t *ctx)
{
    ecs_os_free(ctx->host);
    box_asset_strings_free(&ctx->loads);
    box_asset_strings_free(&ctx->deps);
    ecs_vec_fini_t(NULL, &ctx->stamps, box_file_stamp_t);
    ecs_os_free(ctx);
}

void box_asset_eval_fini(
    box_asset_eval_t *ev)
{
    box_asset_eval_free(ev);
    box_asset_strings_free(&ev->files);
    box_asset_strings_free(&ev->errors);
    ecs_vec_fini_t(NULL, &ev->scripts, ecs_entity_t);
}

void box_asset_contexts_fini(
    ecs_map_t *contexts)
{
    ecs_map_iter_t it = ecs_map_iter(contexts);
    while (ecs_map_next(&it)) {
        box_asset_context_free(ecs_map_ptr(&it));
    }

    ecs_map_fini(contexts);
}

/** Get the file an include statement of a script file names, which flecs script finds from the
 * folder of the script file.
 *
 * @param includer The script file
 * @param inc The include statement as written
 * @return The file, owned by the caller
 */
static char* box_asset_include_path(
    const char *includer,
    const char *inc)
{
    const char *slash = strrchr(includer, '/');
    int32_t len = slash ? (int32_t)(slash - includer) : 0;
    ecs_size_t n = ecs_os_strlen(inc), ext = ecs_os_strlen(BOX_ASSET_CONTEXT_EXT);
    bool has_ext = n > ext && !strcmp(inc + n - ext, BOX_ASSET_CONTEXT_EXT);

    return flecs_asprintf("%.*s%s%s%s", len, includer, slash ? "/" : "", inc,
        has_ext ? "" : BOX_ASSET_CONTEXT_EXT);
}

/** Get the include statements of a script file.
 *
 * @param world The world
 * @param file The file
 * @return The includes as written (char*), NULL when the file is not found
 */
static const ecs_vec_t* box_asset_includes(
    ecs_world_t *world,
    const char *file)
{
    char *located = box_file_locate_cwd(file);
    const ecs_vec_t *result = located ? box_asset_file_includes(world, file, located) : NULL;
    ecs_os_free(located);

    return result;
}

/** Check whether a script file of a folder includes a file.
 *
 * @param world The world
 * @param path The script file
 * @param file The file
 * @return Whether an include statement of the script file names the file
 */
static bool box_asset_includes_file(
    ecs_world_t *world,
    const char *path,
    const char *file)
{
    const ecs_vec_t *incs = strcmp(path, file) ? box_asset_includes(world, path) : NULL;
    bool result = false;
    int32_t i;
    for (i = 0; incs && !result && i < ecs_vec_count(incs); i ++) {
        char *r = box_asset_include_path(path, *ecs_vec_get_t(incs, char*, i));
        result = !strcmp(r, file);
        ecs_os_free(r);
    }

    return result;
}

/** Find a script file that includes a file. An include names a file in the folder of the script
 * or a folder under it, so the script is in the folder of the file or a folder above it.
 *
 * @param world The world
 * @param file The file
 * @return The script file, owned by the caller, NULL when none includes the file
 */
static char* box_asset_includer(
    ecs_world_t *world,
    const char *file)
{
    char *dir = ecs_os_strdup(file);
    char *slash = strrchr(dir, '/');
    char *result = NULL;
    size_t ext = strlen(BOX_ASSET_CONTEXT_EXT);
    int32_t depth, i;
    for (depth = 0; slash && slash != dir && !result && depth < BOX_ASSET_CONTEXT_DEPTH;
        depth ++)
    {
        ecs_vec_t entries;
        char *located;
        slash[0] = '\0';
        located = box_file_locate_cwd(dir);
        ecs_vec_init_t(NULL, &entries, box_file_entry_t, 0);
        if (located) {
            box_file_list(located, &entries);
        }

        for (i = 0; !result && i < ecs_vec_count(&entries); i ++) {
            const box_file_entry_t *entry = ecs_vec_get_t(&entries, box_file_entry_t, i);
            size_t len = strlen(entry->name);
            char *path = NULL;
            if (!entry->dir && len > ext && !strcmp(entry->name + len - ext,
                BOX_ASSET_CONTEXT_EXT))
            {
                path = flecs_asprintf("%s/%s", dir, entry->name);
            }

            if (path && box_asset_includes_file(world, path, file)) {
                result = path;
                path = NULL;
            }

            ecs_os_free(path);
        }

        box_file_list_free(&entries);
        ecs_os_free(located);
        slash = strrchr(dir, '/');
    }

    ecs_os_free(dir);

    return result;
}

/** Check whether a vector of strings has a string.
 *
 * @param vec Vector of char*
 * @param str The string
 * @return Whether an element equals the string
 */
static bool box_asset_strings_has(
    const ecs_vec_t *vec,
    const char *str)
{
    bool result = false;
    int32_t i;
    for (i = 0; !result && i < ecs_vec_count(vec); i ++) {
        result = !strcmp(*ecs_vec_get_t(vec, char*, i), str);
    }

    return result;
}

/** Add the files a script file includes before another one to the loads of a context.
 *
 * @param world The world
 * @param ctx The context
 * @param includer The script file
 * @param next The file it includes that ends the files that are added
 */
static void box_asset_context_add(
    ecs_world_t *world,
    box_asset_context_t *ctx,
    const char *includer,
    const char *next)
{
    const ecs_vec_t *incs = box_asset_includes(world, includer);
    int32_t i;
    for (i = 0; incs && i < ecs_vec_count(incs); i ++) {
        char *r = box_asset_include_path(includer, *ecs_vec_get_t(incs, char*, i));
        if (!strcmp(r, next)) {
            ecs_os_free(r);
            break;
        }

        if (box_asset_strings_has(&ctx->loads, r)) {
            ecs_os_free(r);
        } else {
            ecs_vec_append_t(NULL, &ctx->loads, char*)[0] = r;
        }
    }
}

/** Find the context of a script file: the files a scene that includes it, directly or through
 * the files it includes, loads before it. Their stamps and the hash of their code are kept.
 *
 * @param world The world
 * @param file The file
 * @return The context, owned by the caller
 */
static box_asset_context_t* box_asset_context_find(
    ecs_world_t *world,
    const char *file)
{
    box_asset_context_t *ctx = ecs_os_calloc_t(box_asset_context_t);
    int32_t i, depth;
    ecs_vec_init_t(NULL, &ctx->loads, char*, 0);
    ecs_vec_init_t(NULL, &ctx->deps, char*, 0);
    ecs_vec_init_t(NULL, &ctx->stamps, box_file_stamp_t, 0);
    ecs_vec_append_t(NULL, &ctx->deps, char*)[0] = ecs_os_strdup(file);
    for (depth = 0; depth < BOX_ASSET_CONTEXT_DEPTH; depth ++) {
        char *inc = box_asset_includer(world, *ecs_vec_last_t(&ctx->deps, char*));
        if (!inc || box_asset_strings_has(&ctx->deps, inc)) {
            ecs_os_free(inc);
            break;
        }

        ecs_vec_append_t(NULL, &ctx->deps, char*)[0] = inc;
    }

    ctx->host = ecs_os_strdup(*ecs_vec_last_t(&ctx->deps, char*));
    for (i = ecs_vec_count(&ctx->deps) - 1; i > 0; i --) {
        box_asset_context_add(world, ctx, *ecs_vec_get_t(&ctx->deps, char*, i),
            *ecs_vec_get_t(&ctx->deps, char*, i - 1));
    }

    ctx->hash = BOX_HASH_SEED;
    for (i = 0; i < ecs_vec_count(&ctx->loads); i ++) {
        const char *load = *ecs_vec_get_t(&ctx->loads, char*, i);
        char *located = box_file_locate_cwd(load);
        char *code = located ? box_file_read(located, 0, NULL) : NULL;
        ctx->hash = box_hash_bytes(ctx->hash, load, ecs_os_strlen(load) + 1);
        ctx->hash = box_hash_bytes(ctx->hash, code ? code : "", ecs_os_strlen(code));
        if (!box_asset_strings_has(&ctx->deps, load)) {
            ecs_vec_append_t(NULL, &ctx->deps, char*)[0] = ecs_os_strdup(load);
        }

        ecs_os_free(code);
        ecs_os_free(located);
    }

    ecs_vec_append_t(NULL, &ctx->loads, char*)[0] = ecs_os_strdup(file);
    for (i = 0; i < ecs_vec_count(&ctx->deps); i ++) {
        char *located = box_file_locate_cwd(*ecs_vec_get_t(&ctx->deps, char*, i));
        box_file_stamp(located, ecs_vec_append_t(NULL, &ctx->stamps, box_file_stamp_t));
        ecs_os_free(located);
    }

    return ctx;
}

/** Check whether the files a context was found from are as they were.
 *
 * @param ctx The context
 * @return Whether every file has the stamp it had
 */
static bool box_asset_context_current(
    const box_asset_context_t *ctx)
{
    bool result = true;
    int32_t i;
    for (i = 0; result && i < ecs_vec_count(&ctx->deps); i ++) {
        char *located = box_file_locate_cwd(*ecs_vec_get_t(&ctx->deps, char*, i));
        box_file_stamp_t stamp;
        box_file_stamp(located, &stamp);
        result = box_file_stamp_equals(&stamp,
            ecs_vec_get_t(&ctx->stamps, box_file_stamp_t, i));
        ecs_os_free(located);
    }

    return result;
}

const box_asset_context_t* box_asset_context_get(
    ecs_world_t *world,
    ecs_map_t *contexts,
    const char *file)
{
    uint64_t key = box_hash_bytes(BOX_HASH_SEED, file, ecs_os_strlen(file));
    box_asset_context_t *ctx = ecs_map_get_deref(contexts, box_asset_context_t, key);
    if (ctx && (strcmp(*ecs_vec_last_t(&ctx->loads, char*), file) ||
        !box_asset_context_current(ctx)))
    {
        box_asset_context_free(ctx);
        ecs_map_remove(contexts, key);
        ctx = NULL;
    }

    if (!ctx) {
        ctx = box_asset_context_find(world, file);
        ecs_map_insert_ptr(contexts, key, ctx);
    }

    return ctx;
}

void box_asset_context_watch(
    ecs_world_t *world,
    int32_t watch,
    const box_asset_context_t *ctx,
    ecs_entity_t e)
{
    int32_t i;
    for (i = 1; i < ecs_vec_count(&ctx->deps); i ++) {
        char *located = box_file_locate_cwd(*ecs_vec_get_t(&ctx->deps, char*, i));
        if (located) {
            box_file_watch_add(world, watch, e, located,
                ecs_vec_get_t(&ctx->stamps, box_file_stamp_t, i));
        }

        ecs_os_free(located);
    }
}

/** Create the world of the previews. Its surfaces are not created, a world that never runs has
 * no use for them.
 *
 * @param ev The world of the previews
 */
static void box_asset_eval_create(
    box_asset_eval_t *ev)
{
    ecs_entity_t surface_on_set;
    ecs_vec_t errors;
    box_asset_log_start(&errors);
    ev->world = ecs_init();
    ECS_IMPORT(ev->world, Box);
    surface_on_set = ecs_lookup(ev->world, "box.surface.OnSet");
    if (surface_on_set) {
        ecs_enable(ev->world, surface_on_set, false);
    }

    ecs_os_free(box_asset_log_stop(&errors));
    ev->fresh = true;
    ev->idle = 0;
}

/** Find a file the world of the previews loaded.
 *
 * @param ev The world of the previews
 * @param file The file
 * @return Its index in the files of the world, -1 when it did not load it
 */
static int32_t box_asset_eval_index(
    const box_asset_eval_t *ev,
    const char *file)
{
    int32_t i, result = -1;
    for (i = 0; result < 0 && i < ecs_vec_count(&ev->files); i ++) {
        if (!strcmp(*ecs_vec_get_t(&ev->files, char*, i), file)) {
            result = i;
        }
    }

    return result;
}

/** Check whether the world of the previews loaded a file, itself or by the include of a file it
 * loaded, which names the script of the file by the path of the file.
 *
 * @param ev The world of the previews
 * @param file The file
 * @return Whether the world has a script of the file
 */
static bool box_asset_eval_has(
    const box_asset_eval_t *ev,
    const char *file)
{
    ecs_entity_t e = box_asset_eval_index(ev, file) >= 0 ? 0
        : ecs_lookup_path_w_sep(ev->world, 0, file, "/", "/", false);

    return box_asset_eval_index(ev, file) >= 0 || (e && ecs_has(ev->world, e, EcsScript));
}

/** Load a file into the world of the previews as a managed script named by the path of the file,
 * as an include names it. It loads leniently, a file may lean on what a scene loads that the
 * world does not have, and the log of the load is kept as the error of the file.
 *
 * @param ev The world of the previews
 * @param file The file
 */
static void box_asset_eval_load(
    box_asset_eval_t *ev,
    const char *file)
{
    char *located = box_file_locate_cwd(file);
    ecs_entity_t scope = ecs_set_scope(ev->world, 0);
    ecs_entity_t e = 0;
    ecs_vec_t errors;
    char *log;
    box_asset_log_start(&errors);
    if (located) {
        e = ecs_new_from_path_w_sep(ev->world, 0, file, "/", "/");
        ecs_script_init(ev->world, &(ecs_script_desc_t){
            .entity = e,
            .filename = located,
            .skip_unknown = true
        });
    }

    log = box_asset_log_stop(&errors);
    ecs_set_scope(ev->world, scope);
    if (log && !log[0]) {
        ecs_os_free(log);
        log = NULL;
    }

    ecs_vec_append_t(NULL, &ev->files, char*)[0] = ecs_os_strdup(file);
    ecs_vec_append_t(NULL, &ev->errors, char*)[0] = log;
    ecs_vec_append_t(NULL, &ev->scripts, ecs_entity_t)[0] = e;
    ecs_os_free(located);
}

const char* box_asset_eval_error(
    const box_asset_eval_t *ev,
    const char *file)
{
    int32_t i = box_asset_eval_index(ev, file);

    return i >= 0 ? *ecs_vec_get_t(&ev->errors, char*, i) : NULL;
}

bool box_asset_eval_step(
    box_asset_eval_t *ev,
    const box_asset_context_t *ctx)
{
    bool result = false;
    int32_t i;
    ev->idle = 0;
    if (!ev->world) {
        box_asset_eval_create(ev);
        goto done;
    }

    if (ev->host && strcmp(ev->host, ctx->host)) {
        box_asset_eval_unload(ev);
        goto done;
    }

    if (!ev->host) {
        ev->host = ecs_os_strdup(ctx->host);
    }

    for (i = 0; i < ecs_vec_count(&ctx->loads); i ++) {
        const char *load = *ecs_vec_get_t(&ctx->loads, char*, i);
        if (!box_asset_eval_has(ev, load)) {
            box_asset_eval_load(ev, load);
            goto done;
        }
    }

    result = true;
done:
    return result;
}

