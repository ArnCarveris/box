/**
 * @file asset/declarations.c
 * @brief The templates and prefabs the script files under a folder declare, from the code of
 * the files parsed with flecs script and not evaluated.
 *
 * A file a script of the world was loaded from is parsed from the code of the script, which has
 * the edits that were not saved. The declarations of a file are kept with its stamp or the hash
 * of that code, so a listing parses only the files that changed since the last one.
 */

#include "asset.h"
#include <ctype.h>
#include <string.h>
#include <sys/stat.h>
#include "../posix.h"

/** Extension of a script file */
#define BOX_ASSET_SCRIPT_EXT ".flecs"

/** Deepest folder level a listing walks */
#define BOX_ASSET_DEPTH_MAX (16)

/** Largest script file a listing parses */
#define BOX_ASSET_FILE_MAX (16 * 1024 * 1024)

/** The declarations of one script file */
typedef struct box_asset_file_t {
    char *path;             /**< The file, as the folder that was listed names it */
    box_file_stamp_t stamp; /**< Stamp of the file when it was parsed */
    uint64_t code;          /**< Hash of the code of the script it was parsed from, 0 when it
                             *   was parsed from the file */
    ecs_vec_t decls;        /**< AssetDeclaration of the file */
    ecs_vec_t includes;     /**< char*, the include statements of the file */
    uint32_t seen;          /**< Listing that last found the file */
} box_asset_file_t;

/** The files of the listings of a world */
typedef struct box_asset_files_t {
    ecs_map_t files;        /**< Hash of the path to box_asset_file_t* */
    uint32_t listing;       /**< Counter of the listings */
} box_asset_files_t;

/** The scripts of a world that were loaded from a file, for a listing */
typedef struct box_asset_scripts_t {
    ecs_map_t files;        /**< Hash of the identity of a file to its EcsScript */
} box_asset_scripts_t;

/** Singleton that owns the files of the listings of a world */
typedef struct AssetFiles {
    box_asset_files_t *files; /**< The files */
} AssetFiles;

static ECS_COMPONENT_DECLARE(AssetFiles);

/** Free the declarations of a file.
 *
 * @param decls The vector of AssetDeclaration
 */
static void box_asset_decls_free(
    ecs_vec_t *decls)
{
    int32_t i, p, count = ecs_vec_count(decls);
    AssetDeclaration *elems = ecs_vec_first(decls);
    for (i = 0; i < count; i ++) {
        AssetProp *props = ecs_vec_first(&elems[i].props);
        for (p = 0; p < ecs_vec_count(&elems[i].props); p ++) {
            ecs_os_free(props[p].name);
            ecs_os_free(props[p].type);
            ecs_os_free(props[p].value);
        }

        ecs_vec_fini_t(NULL, &elems[i].props, AssetProp);
        ecs_os_free(elems[i].name);
        ecs_os_free(elems[i].path);
        ecs_os_free(elems[i].kind);
        ecs_os_free(elems[i].file);
        ecs_os_free(elems[i].base);
    }

    ecs_vec_fini_t(NULL, decls, AssetDeclaration);
}

/** Free a file and what it keeps.
 *
 * @param file The file
 */
static void box_asset_file_free(
    box_asset_file_t *file)
{
    int32_t i;
    char **includes = ecs_vec_first(&file->includes);
    for (i = 0; i < ecs_vec_count(&file->includes); i ++) {
        ecs_os_free(includes[i]);
    }

    ecs_vec_fini_t(NULL, &file->includes, char*);
    box_asset_decls_free(&file->decls);
    ecs_os_free(file->path);
    ecs_os_free(file);
}

/** Free the files of the listings of a world.
 *
 * @param ptr The box_asset_files_t
 */
static void box_asset_files_free(
    void *ptr)
{
    box_asset_files_t *files = ptr;
    ecs_map_iter_t it = ecs_map_iter(&files->files);
    while (ecs_map_next(&it)) {
        box_asset_file_free(ecs_map_ptr(&it));
    }

    ecs_map_fini(&files->files);
    ecs_os_free(files);
}

/** Get the files of the listings of a world.
 *
 * @param world The world
 * @return The files, NULL when box.asset is not imported
 */
static box_asset_files_t* box_asset_files_get(
    const ecs_world_t *world)
{
    const AssetFiles *f = ecs_id(AssetFiles) ? ecs_singleton_get(world, AssetFiles) : NULL;

    return f ? f->files : NULL;
}

/** Hash the path of a file.
 *
 * @param path The file
 * @return The hash
 */
static uint64_t box_asset_path_hash(
    const char *path)
{
    return box_hash_bytes(BOX_HASH_SEED, path, ecs_os_strlen(path));
}

/** Hash the identity of a file, the same for every path of the file.
 * On Windows, whose st_ino is always 0, the identity is the full path, case folded.
 *
 * @param located The file as it is found from the working directory
 * @return The hash, 0 when the file is missing
 */
static uint64_t box_asset_file_id(
    const char *located)
{
    struct stat st;
    uint64_t result = 0;
#ifdef _WIN32
    char full[PATH_MAX];
    if (located && !stat(located, &st) && realpath(located, full)) {
        char *c;
        for (c = full; *c; c ++) {
            *c = *c == '/' ? '\\' : (char)tolower((unsigned char)*c);
        }

        result = box_hash_bytes(BOX_HASH_SEED, full, ecs_os_strlen(full));
    }
#else
    if (located && !stat(located, &st)) {
        uint64_t id[2] = { (uint64_t)st.st_dev, (uint64_t)st.st_ino };
        result = box_hash_bytes(BOX_HASH_SEED, id, ECS_SIZEOF(id));
    }
#endif

    return result;
}

/** Find the scripts of a world that were loaded from a file.
 *
 * @param world The world
 * @param scripts Receives the scripts by the identity of their file
 */
static void box_asset_scripts_init(
    const ecs_world_t *world,
    box_asset_scripts_t *scripts)
{
    ecs_iter_t it = ecs_each(world, EcsScript);
    int32_t i;
    ecs_map_init(&scripts->files, NULL);
    while (ecs_each_next(&it)) {
        const EcsScript *sc = ecs_field(&it, EcsScript, 0);
        for (i = 0; i < it.count; i ++) {
            char *located = sc[i].filename && sc[i].code && !sc[i].template_
                ? box_file_locate_cwd(sc[i].filename) : NULL;
            uint64_t id = box_asset_file_id(located);
            if (id) {
                ecs_map_ensure(&scripts->files, id)[0] = (ecs_map_val_t)(uintptr_t)&sc[i];
            }

            ecs_os_free(located);
        }
    }
}

/** Copy a string, an empty string for NULL.
 *
 * @param str The string
 * @return The copy
 */
static char* box_asset_strdup(
    const char *str)
{
    return ecs_os_strdup(str ? str : "");
}

/** Add the declarations flecs script found in a file to the declarations of the file.
 *
 * @param file The file
 * @param found The declarations of the parsed file
 */
static void box_asset_file_fill(
    box_asset_file_t *file,
    const ecs_script_decls_t *found)
{
    int32_t i, p;
    const ecs_script_decl_t *decls = ecs_vec_first(&found->decls);
    char *const *includes = ecs_vec_first(&found->includes);
    for (i = 0; i < ecs_vec_count(&found->decls); i ++) {
        const ecs_script_decl_t *d = &decls[i];
        const char *dot = strrchr(d->path, '.');
        AssetDeclaration *out = ecs_vec_append_t(NULL, &file->decls, AssetDeclaration);
        const ecs_script_decl_prop_t *props = ecs_vec_first(&d->props);
        out->name = ecs_os_strdup(dot ? dot + 1 : d->path);
        out->path = ecs_os_strdup(d->path);
        out->kind = ecs_os_strdup(d->kind == EcsScriptDeclTemplate ? "template" : "prefab");
        out->file = ecs_os_strdup(file->path);
        out->line = d->line;
        out->base = box_asset_strdup(d->base);
        ecs_vec_init_t(NULL, &out->props, AssetProp, 0);
        for (p = 0; p < ecs_vec_count(&d->props); p ++) {
            AssetProp *prop = ecs_vec_append_t(NULL, &out->props, AssetProp);
            prop->name = box_asset_strdup(props[p].name);
            prop->type = box_asset_strdup(props[p].type);
            prop->value = box_asset_strdup(props[p].value);
        }
    }

    for (i = 0; i < ecs_vec_count(&found->includes); i ++) {
        ecs_vec_append_t(NULL, &file->includes, char*)[0] = ecs_os_strdup(includes[i]);
    }
}

/** Parse a file and keep its declarations, none when it does not parse. The errors of a file
 * that does not parse are not logged: a listing finds the files of a project as they are.
 *
 * @param world The world
 * @param file The file
 * @param located The file as it is found from the working directory
 * @param loaded The code of the script the world loaded from the file, NULL for none
 */
static void box_asset_file_parse(
    ecs_world_t *world,
    box_asset_file_t *file,
    const char *located,
    const char *loaded)
{
    char *code = loaded ? ecs_os_strdup(loaded) : box_file_read(located, BOX_ASSET_FILE_MAX, NULL);
    ecs_script_eval_result_t result = {0};
    ecs_script_t *script = NULL;
    ecs_script_decls_t found;
    if (code) {
        ecs_log_start_capture(true);
        script = ecs_script_parse(world, file->path, code, NULL, &result);
        ecs_os_free(ecs_log_stop_capture());
    }

    if (script) {
        ecs_script_decls_init(script, &found);
        box_asset_file_fill(file, &found);
        ecs_script_decls_fini(&found);
        ecs_script_free(script);
    }

    ecs_os_free(result.error);
    ecs_os_free(code);
}

/** Get the declarations of a file, parsed again when its stamp or the code of the script the
 * world loaded from it changed.
 *
 * @param world The world
 * @param files The files of the listings
 * @param scripts The scripts of the world loaded from a file
 * @param path The file as the listing names it
 * @param located The file as it is found from the working directory
 * @return The file
 */
static box_asset_file_t* box_asset_file_get(
    ecs_world_t *world,
    box_asset_files_t *files,
    const box_asset_scripts_t *scripts,
    const char *path,
    const char *located)
{
    uint64_t key = box_asset_path_hash(path);
    box_asset_file_t *file = ecs_map_get_deref(&files->files, box_asset_file_t, key);
    ecs_map_val_t *found = ecs_map_count(&scripts->files)
        ? ecs_map_get(&scripts->files, box_asset_file_id(located)) : NULL;
    const EcsScript *loaded = found ? (const EcsScript*)(uintptr_t)*found : NULL;
    uint64_t code = loaded
        ? box_hash_bytes(BOX_HASH_SEED, loaded->code, ecs_os_strlen(loaded->code)) | 1 : 0;
    box_file_stamp_t stamp;
    box_file_stamp(located, &stamp);
    if (file && (strcmp(file->path, path) || file->code != code ||
        (!code && !box_file_stamp_equals(&file->stamp, &stamp))))
    {
        box_asset_file_free(file);
        ecs_map_remove(&files->files, key);
        file = NULL;
    }

    if (!file) {
        file = ecs_os_calloc_t(box_asset_file_t);
        file->path = ecs_os_strdup(path);
        file->stamp = stamp;
        file->code = code;
        ecs_vec_init_t(NULL, &file->decls, AssetDeclaration, 0);
        ecs_vec_init_t(NULL, &file->includes, char*, 0);
        box_asset_file_parse(world, file, located, loaded ? loaded->code : NULL);
        ecs_map_insert_ptr(&files->files, key, file);
    }

    file->seen = files->listing;

    return file;
}

/** Copy the declarations of a file into a listing.
 *
 * @param file The file
 * @param out Vector of AssetDeclaration
 */
static void box_asset_file_out(
    const box_asset_file_t *file,
    ecs_vec_t *out)
{
    int32_t i, p;
    const AssetDeclaration *decls = ecs_vec_first(&file->decls);
    for (i = 0; i < ecs_vec_count(&file->decls); i ++) {
        const AssetDeclaration *d = &decls[i];
        AssetDeclaration *o = ecs_vec_append_t(NULL, out, AssetDeclaration);
        const AssetProp *props = ecs_vec_first(&d->props);
        o->name = ecs_os_strdup(d->name);
        o->path = ecs_os_strdup(d->path);
        o->kind = ecs_os_strdup(d->kind);
        o->file = ecs_os_strdup(d->file);
        o->line = d->line;
        o->base = ecs_os_strdup(d->base);
        ecs_vec_init_t(NULL, &o->props, AssetProp, 0);
        for (p = 0; p < ecs_vec_count(&d->props); p ++) {
            AssetProp *prop = ecs_vec_append_t(NULL, &o->props, AssetProp);
            prop->name = ecs_os_strdup(props[p].name);
            prop->type = ecs_os_strdup(props[p].type);
            prop->value = ecs_os_strdup(props[p].value);
        }
    }
}

/** List the declarations of the script files under a folder and its folders.
 *
 * @param world The world
 * @param files The files of the listings
 * @param scripts The scripts of the world loaded from a file
 * @param dir The folder, as the listing names it
 * @param located The folder as it is found from the working directory
 * @param depth Folder levels above this one
 * @param out Vector of AssetDeclaration
 */
static void box_asset_list_dir(
    ecs_world_t *world,
    box_asset_files_t *files,
    const box_asset_scripts_t *scripts,
    const char *dir,
    const char *located,
    int32_t depth,
    ecs_vec_t *out)
{
    ecs_vec_t entries;
    int32_t i, count;
    box_file_entry_t *list;
    size_t ext_len = strlen(BOX_ASSET_SCRIPT_EXT);
    ecs_vec_init_t(NULL, &entries, box_file_entry_t, 0);
    box_file_list(located, &entries);
    list = ecs_vec_first(&entries);
    count = ecs_vec_count(&entries);
    for (i = 0; i < count; i ++) {
        size_t len = strlen(list[i].name);
        char *path = flecs_asprintf("%s/%s", dir, list[i].name);
        char *found = flecs_asprintf("%s/%s", located, list[i].name);
        if (list[i].dir && depth < BOX_ASSET_DEPTH_MAX) {
            box_asset_list_dir(world, files, scripts, path, found, depth + 1, out);
        } else if (!list[i].dir && len > ext_len &&
            !strcmp(list[i].name + len - ext_len, BOX_ASSET_SCRIPT_EXT))
        {
            box_asset_file_out(box_asset_file_get(world, files, scripts, path, found), out);
        }

        ecs_os_free(found);
        ecs_os_free(path);
    }

    box_file_list_free(&entries);
}

/** Forget the files under a folder that the last listing did not find.
 *
 * @param files The files of the listings
 * @param folder The folder that was listed, as the listing names it
 */
static void box_asset_files_sweep(
    box_asset_files_t *files,
    const char *folder)
{
    ecs_size_t len = ecs_os_strlen(folder);
    ecs_vec_t gone;
    int32_t i;
    ecs_map_iter_t it = ecs_map_iter(&files->files);
    ecs_vec_init_t(NULL, &gone, uint64_t, 0);
    while (ecs_map_next(&it)) {
        box_asset_file_t *file = ecs_map_ptr(&it);
        if (file->seen != files->listing && !strncmp(file->path, folder, (size_t)len) &&
            file->path[len] == '/')
        {
            ecs_vec_append_t(NULL, &gone, uint64_t)[0] = ecs_map_key(&it);
        }
    }

    for (i = 0; i < ecs_vec_count(&gone); i ++) {
        uint64_t key = *ecs_vec_get_t(&gone, uint64_t, i);
        box_asset_file_free(ecs_map_get_deref(&files->files, box_asset_file_t, key));
        ecs_map_remove(&files->files, key);
    }

    ecs_vec_fini_t(NULL, &gone, uint64_t);
}

void box_asset_declarations(
    ecs_world_t *world,
    const char *folder,
    ecs_vec_t *out)
{
    box_asset_files_t *files = box_asset_files_get(world);
    char *located = folder && folder[0] ? box_file_locate_cwd(folder) : NULL;
    box_asset_scripts_t scripts;
    struct stat st;
    if (!files || !located || stat(located, &st)) {
        goto done;
    }

    box_asset_scripts_init(world, &scripts);
    files->listing ++;
    if (S_ISDIR(st.st_mode)) {
        box_asset_list_dir(world, files, &scripts, folder, located, 0, out);
        box_asset_files_sweep(files, folder);
    } else {
        box_asset_file_out(box_asset_file_get(world, files, &scripts, folder, located), out);
    }

    ecs_map_fini(&scripts.files);
done:
    ecs_os_free(located);
}

const ecs_vec_t* box_asset_file_includes(
    ecs_world_t *world,
    const char *file,
    const char *located)
{
    box_asset_files_t *files = box_asset_files_get(world);
    box_asset_file_t *f = files && file ? ecs_map_get_deref(
        &files->files, box_asset_file_t, box_asset_path_hash(file)) : NULL;
    box_asset_scripts_t none;
    box_file_stamp_t stamp;
    if (f && !strcmp(f->path, file) && f->code) {
        goto done;
    }

    box_file_stamp(located, &stamp);
    if (files && located && stamp.sec >= 0 &&
        (!f || strcmp(f->path, file) || !box_file_stamp_equals(&f->stamp, &stamp)))
    {
        ecs_map_init(&none.files, NULL);
        f = box_asset_file_get(world, files, &none, file, located);
        ecs_map_fini(&none.files);
    }

done:
    return f && !strcmp(f->path, file) ? &f->includes : NULL;
}

/** The box.asset.declarations function: the templates and prefabs of a script file or of the
 * script files under a folder.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The folder
 * @param result Receives the declarations
 */
static void box_asset_declarations_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const char *folder = *(char**)argv[0].ptr;
    (void)argc;
    box_asset_declarations(ctx->world, folder ? folder : "", result->ptr);
}

void box_asset_declarations_init(
    ecs_world_t *world)
{
    ecs_set_name_prefix(world, "Asset");
    ECS_COMPONENT_DEFINE(world, AssetFiles);
    ecs_set_name_prefix(world, NULL);
    box_state_hooks(world, AssetFiles, box_asset_files_free);

    box_asset_files_t *files = ecs_os_calloc_t(box_asset_files_t);
    ecs_map_init(&files->files, NULL);
    ecs_singleton_set(world, AssetFiles, { .files = files });

    ecs_function(world, {
        .name = "declarations",
        .parent = ecs_get_scope(world),
        .return_type = flecs_script_vector_type(world, ecs_id(AssetDeclaration)),
        .params = {{ .name = "folder", .type = ecs_id(ecs_string_t) }},
        .callback = box_asset_declarations_fn
    });
}
