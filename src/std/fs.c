/**
 * @file std/fs.c
 * @brief The functions of box.std.fs: listing folders, reading and writing text files, and
 * making, renaming, copying and removing files and folders.
 *
 * A relative path is looked for in the working directory and its ancestors, as the paths of
 * scenes and assets are.
 */

#include "std.h"
#include "../app/watch.h"
#include "../posix.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

/** Largest file fs.read reads */
#define BOX_STD_READ_MAX (16 * 1024 * 1024)

/** Deepest folder level fs.copy copies */
#define BOX_STD_COPY_DEPTH (32)

/** Where a file that may not exist yet goes: the file when it exists, else the file in the
 * folder its path names, found as that folder is found.
 *
 * @param file The file
 * @return The path, NULL for an empty path or when neither the file nor its folder is found
 */
static char* box_std_fs_target(
    const char *file)
{
    const char *slash = strrchr(file, '/');
    char *result = box_file_locate_cwd(file);
    if (!result && slash && slash[1]) {
        char *dir = ecs_os_strdup(file);
        char *found;
        dir[slash - file] = '\0';
        found = dir[0] ? box_file_locate_cwd(dir) : ecs_os_strdup("/");
        result = found ? flecs_asprintf("%s/%s", strcmp(found, "/") ? found : "", slash + 1) :
            NULL;
        ecs_os_free(found);
        ecs_os_free(dir);
    } else if (!result && !slash && file[0]) {
        result = ecs_os_strdup(file);
    }

    return result;
}

/** Whether two paths name one file or folder, such as two spellings of a name on a file system
 * that ignores case.
 *
 * @param a The first path
 * @param b The second path
 * @return Whether both exist and are the same
 */
static bool box_std_fs_same(
    const char *a,
    const char *b)
{
    struct stat sa, sb;
    bool result = !stat(a, &sa) && !stat(b, &sb) && sa.st_ino != 0 && sa.st_dev == sb.st_dev &&
        sa.st_ino == sb.st_ino;

    return result;
}

/** Copy a file or a folder with everything in it to a path that does not exist.
 *
 * @param from The file or folder
 * @param to The path of the copy
 * @param depth Folder levels above this one
 * @return Whether everything was copied
 */
static bool box_std_fs_copy_tree(
    const char *from,
    const char *to,
    int32_t depth)
{
    struct stat st;
    bool result = false;
    if (stat(from, &st)) {
        goto done;
    }

    if (S_ISDIR(st.st_mode)) {
        ecs_vec_t entries;
        box_file_entry_t *list;
        int32_t i, count;
        if (depth > BOX_STD_COPY_DEPTH || mkdir(to, 0755)) {
            goto done;
        }

        ecs_vec_init_t(NULL, &entries, box_file_entry_t, 0);
        result = box_file_list(from, &entries);
        list = ecs_vec_first(&entries);
        count = ecs_vec_count(&entries);
        for (i = 0; result && i < count; i ++) {
            char *src = flecs_asprintf("%s/%s", from, list[i].name);
            char *dst = flecs_asprintf("%s/%s", to, list[i].name);
            result = box_std_fs_copy_tree(src, dst, depth + 1);
            ecs_os_free(dst);
            ecs_os_free(src);
        }

        box_file_list_free(&entries);
    } else {
        int64_t size;
        char *bytes = box_file_read(from, 0, &size);
        FILE *f = bytes ? fopen(to, "wb") : NULL;
        if (f) {
            result = fwrite(bytes, 1, (size_t)size, f) == (size_t)size;
            result = !fclose(f) && result;
        }

        ecs_os_free(bytes);
    }

done:
    return result;
}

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
    const char *text = box_std_arg_str(argv, 1);
    char *path = box_std_fs_target(box_std_arg_str(argv, 0));
    FILE *f = path ? fopen(path, "wb") : NULL;
    bool ok = false;
    (void)ctx;
    (void)argc;
    if (f) {
        size_t len = strlen(text);
        ok = fwrite(text, 1, len, f) == len;
        ok = !fclose(f) && ok;
    }

    *(bool*)result->ptr = ok;
    ecs_os_free(path);
}

/** The fs.mkdir function: create a folder in the folder its path names.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The folder
 * @param result Receives whether the folder was created, false when the path exists
 */
static void box_std_fs_mkdir(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const char *dir = box_std_arg_str(argv, 0);
    char *found = box_file_locate_cwd(dir);
    char *path = found ? NULL : box_std_fs_target(dir);
    (void)ctx;
    (void)argc;
    *(bool*)result->ptr = path && !mkdir(path, 0755);
    ecs_os_free(path);
    ecs_os_free(found);
}

/** The fs.rename function: move a file or folder to another path, which must not exist.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The file or folder and its new path
 * @param result Receives whether it was moved
 */
static void box_std_fs_rename(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    char *from = box_file_locate_cwd(box_std_arg_str(argv, 0));
    char *to = from ? box_std_fs_target(box_std_arg_str(argv, 1)) : NULL;
    struct stat st;
    (void)ctx;
    (void)argc;
    *(bool*)result->ptr = to && (stat(to, &st) || box_std_fs_same(from, to)) &&
        !rename(from, to);
    ecs_os_free(to);
    ecs_os_free(from);
}

/** The fs.copy function: copy a file, or a folder with everything in it, to a path that does
 * not exist.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The file or folder and the path of the copy
 * @param result Receives whether everything was copied
 */
static void box_std_fs_copy(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    char *from = box_file_locate_cwd(box_std_arg_str(argv, 0));
    char *to = from ? box_std_fs_target(box_std_arg_str(argv, 1)) : NULL;
    struct stat st;
    (void)ctx;
    (void)argc;
    *(bool*)result->ptr = to && stat(to, &st) && box_std_fs_copy_tree(from, to, 0);
    ecs_os_free(to);
    ecs_os_free(from);
}

/** The fs.remove function: remove a file, or a folder with everything in it.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The file or folder
 * @param result Receives whether it was removed
 */
static void box_std_fs_remove(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    char *path = box_file_locate_cwd(box_std_arg_str(argv, 0));
    struct stat st;
    bool ok = false;
    (void)ctx;
    (void)argc;
    if (path && !stat(path, &st)) {
        if (S_ISDIR(st.st_mode)) {
            box_posix_rmtree(path, 0);
        } else {
            unlink(path);
        }

        ok = stat(path, &st) != 0;
    }

    *(bool*)result->ptr = ok;
    ecs_os_free(path);
}

/** The path functions base, stem, ext and dir: the part of a path the context selects.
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

/** The fs.within function: whether a path is a folder or a path in the folder.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The path and the folder
 * @param result Receives whether the path is the folder or in it
 */
static void box_std_fs_within(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const char *path = box_std_arg_str(argv, 0);
    const char *folder = box_std_arg_str(argv, 1);
    size_t len = strlen(folder);
    (void)ctx;
    (void)argc;
    *(bool*)result->ptr = !strncmp(path, folder, len) && (!path[len] || path[len] == '/');
}

/** The fs.relative function: the name of a file as box names the files of the project, see
 * box_file_relative.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The path
 * @param result Receives the name
 */
static void box_std_fs_relative(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)ctx;
    (void)argc;
    *(char**)result->ptr = box_file_relative(box_std_arg_str(argv, 0));
}

void box_std_fs_init(
    ecs_world_t *world)
{
    static const char *parts[] = { "base", "stem", "ext", "dir" };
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
    ecs_function(world, {
        .name = "mkdir", .parent = scope, .return_type = bool_t,
        .params = {{ .name = "folder", .type = string_t }},
        .callback = box_std_fs_mkdir
    });
    ecs_function(world, {
        .name = "rename", .parent = scope, .return_type = bool_t,
        .params = {{ .name = "path", .type = string_t }, { .name = "to", .type = string_t }},
        .callback = box_std_fs_rename
    });
    ecs_function(world, {
        .name = "copy", .parent = scope, .return_type = bool_t,
        .params = {{ .name = "path", .type = string_t }, { .name = "to", .type = string_t }},
        .callback = box_std_fs_copy
    });
    ecs_function(world, {
        .name = "remove", .parent = scope, .return_type = bool_t,
        .params = {{ .name = "path", .type = string_t }},
        .callback = box_std_fs_remove
    });
    ecs_function(world, {
        .name = "within", .parent = scope, .return_type = bool_t,
        .params = {{ .name = "path", .type = string_t }, { .name = "folder", .type = string_t }},
        .callback = box_std_fs_within
    });
    ecs_function(world, {
        .name = "relative", .parent = scope, .return_type = string_t,
        .params = {{ .name = "path", .type = string_t }},
        .callback = box_std_fs_relative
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
