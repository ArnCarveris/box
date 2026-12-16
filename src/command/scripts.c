/**
 * @file command/scripts.c
 * @brief The commands that load, unload and write scripts and run a command line, and the
 * commands that scripts define: the scripts of etc/commands, loaded when box is imported.
 *
 * A script adds a command by declaring a function in the module box.command.commands. A script
 * of etc/commands does so for as long as the world lives, without native code.
 */

#include "command.h"
#include "../app/watch.h"
#include "../app/script_load.inl"
#include <string.h>

/** Folder of the scripts that define commands, relative to the working directory or an ancestor */
#define BOX_COMMAND_SCRIPTS_DIR "etc/commands"

/** Extension of a script file */
#define BOX_COMMAND_SCRIPT_EXT ".flecs"

/** Singleton with the scripts script_unload unloads at the start of the next frame and the
 * session run uses outside of a session */
typedef struct BoxCommandScripts {
    ecs_vec_t unloads;      /**< ecs_entity_t, the scripts to unload */
    ecs_entity_t session;   /**< Session of the lines run outside of a session, 0 before */
} BoxCommandScripts;

/** The BoxCommandScripts component */
static ECS_COMPONENT_DECLARE(BoxCommandScripts);

/** Free the list of BoxCommandScripts.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info of the component
 */
static void box_command_scripts_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    BoxCommandScripts *scripts = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_vec_fini_t(NULL, &scripts[i].unloads, ecs_entity_t);
    }
}

/** Load a script file as a managed script named after its path, or load it again when it is
 * loaded already.
 *
 * @param world The world
 * @param file The file, named by box_file_relative for the entity
 * @return The script entity, 0 when the file was not found or failed to load
 */
static ecs_entity_t box_command_script_load(
    ecs_world_t *world,
    const char *file)
{
    char *name = box_file_relative(file);
    char *path = name ? box_file_locate_cwd(name) : NULL;
    ecs_entity_t scope, result = 0;
    const EcsScript *loaded;
    if (!path) {
        ecs_err("script '%s' not found", file);
        goto done;
    }

    scope = ecs_set_scope(world, 0);
    result = ecs_new_from_path_w_sep(world, 0, name, "/", "/");
    if (ecs_has(world, result, EcsScript)) {
        if (ecs_script_reload(world, result, NULL)) {
            result = 0;
        }
    } else {
        result = box_script_load_file(world, result, path);
    }

    ecs_set_scope(world, scope);
    loaded = result ? ecs_get(world, result, EcsScript) : NULL;
    if (!loaded || !loaded->script || loaded->error) {
        ecs_err("failed to load script '%s'", file);
        result = 0;
    }

done:
    ecs_os_free(path);
    ecs_os_free(name);

    return result;
}

/** The script_load command: load a script file as a managed script.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The file
 * @param result Receives the script entity
 */
static void box_cmd_script_load(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    *(ecs_entity_t*)result->ptr = box_command_script_load(ctx->world, *(char**)argv[0].ptr);
}

/** The script_of command: the script a file is loaded as, the entity named after the name
 * box_file_relative gives the file, as script_load and include name it. A reactive script calls
 * it again when the script is loaded or unloaded.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The file
 * @param result Receives the script entity, 0 when the file is not loaded
 */
static void box_cmd_script_of(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    char *named = box_file_relative(*(char**)argv[0].ptr);
    const char *file = named;
    ecs_entity_t cur = 0;
    bool found = false;
    (void)argc;
    while (file && file[0]) {
        const char *slash = strchr(file, '/');
        size_t len = slash ? (size_t)(slash - file) : strlen(file);
        if (len) {
            char *name = ecs_os_malloc((ecs_size_t)len + 1);
            memcpy(name, file, len);
            name[len] = '\0';
            ecs_function_read_child(ctx, cur, name);
            cur = ecs_lookup_child(world, cur, name);
            ecs_os_free(name);
            found = cur != 0;
            if (!cur) {
                break;
            }
        }

        file = slash ? slash + 1 : file + len;
    }

    if (found) {
        ecs_function_read_has(ctx, cur, ecs_id(EcsScript));
    }

    *(ecs_entity_t*)result->ptr = found && ecs_has(world, cur, EcsScript) ? cur : 0;
    ecs_os_free(named);
}

/** The script_unload command: queue a script to be unloaded at the start of the next frame, so
 * a script may unload the script it runs in.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The script
 * @param result Receives whether the script was queued
 */
static void box_cmd_script_unload(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t script = *(ecs_entity_t*)argv[0].ptr;
    BoxCommandScripts *scripts = ecs_singleton_get_mut(world, BoxCommandScripts);
    (void)argc;
    if (!script || !ecs_is_alive(world, script) || !ecs_has(world, script, EcsScript)) {
        ecs_err("not a script");
        goto done;
    }

    *ecs_vec_append_t(NULL, &scripts->unloads, ecs_entity_t) = script;
    *(bool*)result->ptr = true;
done:
    return;
}

/** Unload the scripts script_unload queued: delete what each of them created, then the script.
 *
 * @param it Iterator of the system, which has no terms
 */
static void BoxCommandUnload(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    BoxCommandScripts *scripts = ecs_singleton_get_mut(world, BoxCommandScripts);
    int32_t i, count = scripts ? ecs_vec_count(&scripts->unloads) : 0;
    ecs_vec_t unloads;
    ecs_entity_t *list;
    if (!count) {
        goto done;
    }

    unloads = scripts->unloads;
    ecs_vec_init_t(NULL, &scripts->unloads, ecs_entity_t, 0);
    list = ecs_vec_first(&unloads);
    for (i = 0; i < count; i ++) {
        if (ecs_is_alive(world, list[i]) && ecs_has(world, list[i], EcsScript)) {
            ecs_delete(world, list[i]);
        }
    }

    ecs_vec_fini_t(NULL, &unloads, ecs_entity_t);
done:
    return;
}

/** The script_try_write command: replace the code of a script and return the errors that
 * evaluating it logged, instead of logging them.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The script and its code
 * @param result Receives the errors, one per line, empty when the code evaluated
 */
static void box_cmd_script_try_write(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t script = *(ecs_entity_t*)argv[0].ptr;
    const char *code = *(char**)argv[1].ptr;
    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    ecs_vec_t errors;
    const EcsScript *s;
    int32_t i;
    (void)argc;
    s = script && ecs_is_alive(world, script) ? ecs_get(world, script, EcsScript) : NULL;
    if (!s || s->template_) {
        ecs_err("not a script");
        goto done;
    }

    ecs_vec_init_t(NULL, &errors, char*, 0);
    ecs_log_start_collect_errors(&errors);
    ecs_script(world, { .entity = script, .code = code ? code : "" });
    ecs_log_stop_collect_errors();
    for (i = 0; i < ecs_vec_count(&errors); i ++) {
        char *error = ecs_vec_get_t(&errors, char*, i)[0];
        if (i) {
            ecs_strbuf_appendch(&buf, '\n');
        }

        ecs_strbuf_appendstr(&buf, error);
        ecs_os_free(error);
    }

    ecs_vec_fini_t(NULL, &errors, char*);
done:
    *(char**)result->ptr = ecs_strbuf_get(&buf);
    if (!*(char**)result->ptr) {
        *(char**)result->ptr = ecs_os_strdup("");
    }
}

/** The run command: run a command line and return its output as text. Outside of a session
 * the line runs in a session of its own.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The line
 * @param result Receives the output
 */
static void box_cmd_run(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    const char *line = *(char**)argv[0].ptr;
    ecs_entity_t session = ecs_shell_get_session(world);
    bool failed = false;
    char *out;
    (void)argc;
    if (!session) {
        BoxCommandScripts *scripts = ecs_singleton_get_mut(world, BoxCommandScripts);
        if (!scripts->session || !ecs_is_alive(world, scripts->session)) {
            scripts->session = ecs_shell_session_init(world, NULL);
        }

        session = scripts->session;
    }

    out = box_command_run(world, session, line ? line : "", &failed);
    if (failed) {
        ecs_err("%s", out);
    }

    *(char**)result->ptr = out;
}

void box_command_scripts_load(
    ecs_world_t *world)
{
    char *dir = box_file_locate_cwd(BOX_COMMAND_SCRIPTS_DIR);
    ecs_vec_t entries;
    box_file_entry_t *list;
    int32_t i, count;
    size_t ext = strlen(BOX_COMMAND_SCRIPT_EXT);
    ecs_vec_init_t(NULL, &entries, box_file_entry_t, 0);
    if (!dir || !box_file_list(dir, &entries)) {
        goto done;
    }

    list = ecs_vec_first(&entries);
    count = ecs_vec_count(&entries);
    for (i = 0; i < count; i ++) {
        size_t len = strlen(list[i].name);
        if (!list[i].dir && len > ext && !strcmp(list[i].name + len - ext,
            BOX_COMMAND_SCRIPT_EXT))
        {
            char *file = flecs_asprintf("%s/%s", BOX_COMMAND_SCRIPTS_DIR, list[i].name);
            box_command_script_load(world, file);
            ecs_os_free(file);
        }
    }

done:
    box_file_list_free(&entries);
    ecs_os_free(dir);
}

void box_command_scripts_init(
    ecs_world_t *world)
{
    ECS_COMPONENT_DEFINE(world, BoxCommandScripts);
    ecs_set_hooks(world, BoxCommandScripts, {
        .ctor = flecs_default_ctor,
        .dtor = box_command_scripts_dtor,
        .flags = ECS_TYPE_HOOK_COPY_ILLEGAL | ECS_TYPE_HOOK_MOVE_ILLEGAL
    });
    ecs_singleton_add(world, BoxCommandScripts);

    box_command_register(world, "Load a script file as a managed script, again when it is loaded",
        (ecs_function_desc_t){
            .name = "script_load",
            .return_type = ecs_id(ecs_entity_t),
            .params = {
                { .name = "file", .type = ecs_id(ecs_string_t),
                  .brief = "File, relative to the working directory or an ancestor" }
            },
            .callback = box_cmd_script_load
        });
    box_command_register(world, "The script a file is loaded as, 0 when it is not loaded",
        (ecs_function_desc_t){
            .name = "script_of",
            .return_type = ecs_id(ecs_entity_t),
            .params = {
                { .name = "file", .type = ecs_id(ecs_string_t),
                  .brief = "File, as script_load or an include names it" }
            },
            .callback = box_cmd_script_of,
            .reactive = true
        });
    box_command_register(world,
        "Delete what a script created and the script, at the start of the next frame",
        (ecs_function_desc_t){
            .name = "script_unload",
            .return_type = ecs_id(ecs_bool_t),
            .params = {
                { .name = "script", .type = ecs_id(ecs_entity_t), .brief = "Script to unload" }
            },
            .callback = box_cmd_script_unload
        });
    box_command_register(world,
        "Replace the code of a script and return the errors it logged instead of logging them",
        (ecs_function_desc_t){
            .name = "script_try_write",
            .return_type = ecs_id(ecs_string_t),
            .params = {
                { .name = "script", .type = ecs_id(ecs_entity_t), .brief = "Script" },
                { .name = "code", .type = ecs_id(ecs_string_t), .brief = "Script code" }
            },
            .callback = box_cmd_script_try_write
        });
    box_command_register(world, "Run a command line and return its output as text",
        (ecs_function_desc_t){
            .name = "run",
            .return_type = ecs_id(ecs_string_t),
            .params = {
                { .name = "line", .type = ecs_id(ecs_string_t), .brief = "Command line" }
            },
            .callback = box_cmd_run
        });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Unload" }),
        .phase = EcsPreFrame,
        .run = BoxCommandUnload,
        .immediate = true
    });
}
