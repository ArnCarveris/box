/**
 * @file std/fs.c
 * @brief The functions of box.std.fs: listing folders, and reading and writing text files.
 *
 * A relative path is looked for in the working directory and its ancestors, as the paths of
 * scenes and assets are.
 */

#include "std.h"
#include "../app/watch.h"
#include <stdio.h>
#include <string.h>

/** Largest file fs.read reads */
#define BOX_STD_READ_MAX (16 * 1024 * 1024)

/** The fs.list function: the entries of a folder by name, without hidden entries.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The folder
 * @param result Receives the entries, none when the folder cannot be read
 */
static void box_std_fs_list(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const char *dir = box_std_arg_str(argv, 0);
    char *path = box_file_locate_cwd(dir);
    ecs_vec_t entries;
    box_file_entry_t *list;
    int32_t i, count;
    (void)ctx;
    (void)argc;
    ecs_vec_init_t(NULL, &entries, box_file_entry_t, 0);
    if (path) {
        box_file_list(path, &entries);
    }

    list = ecs_vec_first(&entries);
    count = ecs_vec_count(&entries);
    for (i = 0; i < count; i ++) {
        StdFile *file = ecs_vec_append_t(NULL, result->ptr, StdFile);
        file->name = ecs_os_strdup(list[i].name);
        file->path = flecs_asprintf("%s/%s", dir, list[i].name);
        file->dir = list[i].dir;
        file->size = list[i].size;
    }

    box_file_list_free(&entries);
    ecs_os_free(path);
}

/** The fs.exists function: whether a file or folder exists.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The path
 * @param result Receives whether it exists
 */
static void box_std_fs_exists(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    char *path = box_file_locate_cwd(box_std_arg_str(argv, 0));
    (void)ctx;
    (void)argc;
    *(bool*)result->ptr = path != NULL;
    ecs_os_free(path);
}

/** The fs.read function: the text of a file.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The file
 * @param result Receives the text, empty when the file cannot be read
 */
static void box_std_fs_read(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    char *path = box_file_locate_cwd(box_std_arg_str(argv, 0));
    char *text = path ? box_file_read(path, BOX_STD_READ_MAX, NULL) : NULL;
    (void)ctx;
    (void)argc;
    *(char**)result->ptr = text ? text : ecs_os_strdup("");
    ecs_os_free(path);
}

/** The fs.write function: replace the text of a file, or create it next to the files of the
 * folder its path names.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The file and the text
 * @param result Receives whether the file was written
 */
static void box_std_fs_write(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const char *file = box_std_arg_str(argv, 0);
    const char *text = box_std_arg_str(argv, 1);
    const char *slash = strrchr(file, '/');
    char *path = box_file_locate_cwd(file);
    FILE *f;
    bool ok = false;
    (void)ctx;
    (void)argc;
    if (!path && slash) {
        char *dir = ecs_os_strdup(file);
        char *found;
        dir[slash - file] = '\0';
        found = box_file_locate_cwd(dir);
        path = found ? flecs_asprintf("%s/%s", found, slash + 1) : NULL;
        ecs_os_free(found);
        ecs_os_free(dir);
    }

    f = file[0] ? fopen(path ? path : file, "wb") : NULL;
    if (f) {
        size_t len = strlen(text);
        ok = fwrite(text, 1, len, f) == len;
        ok = !fclose(f) && ok;
    }

    *(bool*)result->ptr = ok;
    ecs_os_free(path);
}

/** The path functions name, stem, ext and dir: the part of a path the context selects.
 *
 * @param ctx The call context, with the index of the function as its context
 * @param argc Number of arguments
 * @param argv The path
 * @param result Receives the part
 */
static void box_std_fs_part(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    intptr_t part = (intptr_t)ctx->ctx;
    const char *path = box_std_arg_str(argv, 0);
    const char *slash = strrchr(path, '/');
    const char *name = slash ? slash + 1 : path;
    const char *dot = strrchr(name, '.');
    char *text;
    (void)argc;
    dot = dot && dot != name ? dot : name + strlen(name);
    if (part == 0) {
        text = ecs_os_strdup(name);
    } else if (part == 1) {
        text = ecs_os_strdup(name);
        text[dot - name] = '\0';
    } else if (part == 2) {
        text = ecs_os_strdup(dot[0] ? dot + 1 : "");
    } else {
        text = ecs_os_strdup(slash ? path : "");
        text[slash ? slash - path : 0] = '\0';
    }

    *(char**)result->ptr = text;
}

void box_std_fs_init(
    ecs_world_t *world)
{
    static const char *parts[] = { "name", "stem", "ext", "dir" };
    ecs_entity_t string_t = ecs_id(ecs_string_t), bool_t = ecs_id(ecs_bool_t);
    ecs_entity_t scope = ecs_entity(world, { .name = "fs" });
    intptr_t i;
    ecs_function(world, {
        .name = "list", .parent = scope,
        .return_type = flecs_script_vector_type(world, ecs_id(StdFile)),
        .params = {{ .name = "folder", .type = string_t }},
        .callback = box_std_fs_list
    });
    ecs_function(world, {
        .name = "exists", .parent = scope, .return_type = bool_t,
        .params = {{ .name = "path", .type = string_t }},
        .callback = box_std_fs_exists
    });
    ecs_function(world, {
        .name = "read", .parent = scope, .return_type = string_t,
        .params = {{ .name = "file", .type = string_t }},
        .callback = box_std_fs_read
    });
    ecs_function(world, {
        .name = "write", .parent = scope, .return_type = bool_t,
        .params = {{ .name = "file", .type = string_t }, { .name = "text", .type = string_t }},
        .callback = box_std_fs_write
    });
    for (i = 0; i < 4; i ++) {
        ecs_function(world, {
            .name = parts[i], .parent = scope, .return_type = string_t,
            .params = {{ .name = "path", .type = string_t }},
            .callback = box_std_fs_part,
            .ctx = (void*)i
        });
    }
}
