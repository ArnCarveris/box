/**
 * @file app/watch.c
 * @brief The file watch of box.app: stamps of the files modules loaded, checked by a pass that
 * runs as a box.jobs job about once per FileWatch.interval (inline at interval 0), and the
 * owners told when one changed.
 */

#include "watch.h"
#include "../jobs/jobs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "../posix.h"

#ifndef _WIN32
#include <dirent.h>
#endif

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

/** Longest path of a folder that a file is searched in */
#define BOX_FILE_PATH_MAX (4096)

/** Seconds a headless frame waits for the pass in flight before its completion runs */
#define BOX_FILE_WATCH_HEADLESS_WAIT (10.0)

/** An owner of a kind, that watches a file or is told about a change */
typedef struct box_watch_ref_t {
    int32_t kind;               /**< Index of the kind */
    ecs_entity_t owner;         /**< The owner entity */
} box_watch_ref_t;

/** A distinct file the registry watches */
typedef struct box_watch_file_t {
    char *path;                 /**< The file as it was read */
    uint64_t hash;              /**< Hash of the path, its key in box_file_watch_t::paths */
    struct box_watch_file_t *next; /**< Next file whose path has the same hash */
    box_file_stamp_t stamp;     /**< Stamp of the last check, the first registration before */
    ecs_vec_t watchers;         /**< box_watch_ref_t, the owners with an entry for the file */
    bool queued;                /**< An owner saw another stamp, the next pass tells it */
} box_watch_file_t;

/** A file an owner watches */
typedef struct box_watch_entry_t {
    box_watch_file_t *file;     /**< The file */
    box_file_stamp_t stamp;     /**< Stamp the load of the owner saw, or the change it was told */
} box_watch_entry_t;

/** The files of one owner */
typedef struct box_watch_owner_t {
    ecs_vec_t entries;          /**< box_watch_entry_t */
} box_watch_owner_t;

/** A kind of owner and how it is told about changes */
typedef struct box_watch_kind_t {
    char *name;                 /**< Name of the kind, for traces */
    box_file_changed_t changed; /**< Tells an owner its file changed */
    void *ctx;                  /**< Passed to changed */
    ecs_map_t owners;           /**< Owner entity to box_watch_owner_t* */
} box_watch_kind_t;

/** A pass over the watched files: a copy of their paths, stat-ed by the work of a job */
typedef struct box_watch_pass_t {
    ecs_vec_t paths;            /**< char*, the files of the pass */
    ecs_vec_t stamps;           /**< box_file_stamp_t, the stamp of each file of the pass */
    int32_t revision;           /**< box_file_watch_t::revision the paths were copied at */
    bool kept;                  /**< The registry keeps the pass for the next one */
} box_watch_pass_t;

/** The watched files of a world */
typedef struct box_file_watch_t {
    ecs_vec_t kinds;            /**< box_watch_kind_t */
    ecs_map_t paths;            /**< Hash of a path to the first box_watch_file_t* with it */
    int32_t file_count;         /**< Distinct files with watchers */
    int32_t revision;           /**< Changes to the distinct files */
    box_watch_pass_t *spare;    /**< The last pass, whose paths the next one reuses */
    ecs_vec_t notify;           /**< box_watch_ref_t, the owners the next poll tells */
    int32_t queued;             /**< Files an owner registered with another stamp */
    double since;               /**< Unscaled seconds since the last pass started, -1 before */
    bool running;               /**< A pass is in flight as a job */
    box_job_group_t group;      /**< Job group of the passes */
    int32_t passes;             /**< Passes applied since the last poll */
    int32_t changes;            /**< Files whose stamp changed since the last poll */
    char *last;                 /**< The file that changed last since the last poll, or NULL */
} box_file_watch_t;

/** Singleton that holds the file watch of a world */
typedef struct FileWatchRegistry {
    box_file_watch_t *watch;    /**< The registry */
} FileWatchRegistry;

static ECS_COMPONENT_DECLARE(FileWatchRegistry);

void box_file_stamp(
    const char *path,
    box_file_stamp_t *stamp)
{
    struct stat st;
    ecs_os_memset_t(stamp, 0, box_file_stamp_t);
    stamp->sec = -1;
    if (!path || stat(path, &st)) {
        goto done;
    }

#ifdef __APPLE__
    stamp->sec = (int64_t)st.st_mtimespec.tv_sec;
    stamp->nsec = (int64_t)st.st_mtimespec.tv_nsec;
#elif defined(_WIN32)
    stamp->sec = (int64_t)st.st_mtime;
#else
    stamp->sec = (int64_t)st.st_mtim.tv_sec;
    stamp->nsec = (int64_t)st.st_mtim.tv_nsec;
#endif
    stamp->size = (int64_t)st.st_size;
done:
    return;
}

bool box_file_stamp_equals(
    const box_file_stamp_t *a,
    const box_file_stamp_t *b)
{
    return a->sec == b->sec && a->nsec == b->nsec && a->size == b->size;
}

/** Check whether a file or folder exists.
 *
 * @param path The path
 * @return Whether it exists
 */
static bool box_file_exists(
    const char *path)
{
    struct stat st;

    return !stat(path, &st);
}

/** Cut the last component off a folder.
 *
 * @param dir The folder, shortened in place
 * @return Whether a component was removed
 */
static bool box_file_parent(
    char *dir)
{
    char *slash = strrchr(dir, '/');
    bool result = slash != NULL && slash != dir;
    if (result) {
        *slash = '\0';
    }

    return result;
}

/** Look for a relative path in a folder and its ancestors.
 *
 * @param dir The folder, shortened in place
 * @param path The relative path
 * @return The path the file was found at, NULL when it was not found
 */
static char* box_file_search(
    char *dir,
    const char *path)
{
    char *result = NULL;
    do {
        result = flecs_asprintf("%s/%s", dir, path);
        if (box_file_exists(result)) {
            break;
        }

        ecs_os_free(result);
        result = NULL;
    } while (box_file_parent(dir));

    return result;
}

/** Get the folder of the running executable.
 *
 * @param dir Receives the folder
 * @param size Bytes of dir
 * @return Whether the folder is known
 */
static bool box_file_exe_dir(
    char *dir,
    size_t size)
{
    bool result = false;
#if defined(__APPLE__)
    uint32_t len = (uint32_t)size;
    result = !_NSGetExecutablePath(dir, &len);
#elif defined(__linux__) && !defined(__EMSCRIPTEN__)
    ssize_t len = readlink("/proc/self/exe", dir, size - 1);
    result = len > 0;
    if (result) {
        dir[len] = '\0';
    }

#else
    (void)dir;
    (void)size;
#endif
    if (result) {
        result = box_file_parent(dir);
    }

    return result;
}

char* box_file_locate_cwd(
    const char *path)
{
    char *result = NULL;
    char dir[BOX_FILE_PATH_MAX];
    if (!path || !path[0]) {
        goto done;
    }

    if (BOX_POSIX_ABSOLUTE(path) || box_file_exists(path)) {
        result = box_file_exists(path) ? ecs_os_strdup(path) : NULL;
        goto done;
    }

    if (getcwd(dir, sizeof(dir))) {
        result = box_file_search(dir, path);
    }

done:
    return result;
}

char* box_file_locate(
    const char *path)
{
    char *result = box_file_locate_cwd(path);
    char dir[BOX_FILE_PATH_MAX];
    if (!result && path && path[0] && !BOX_POSIX_ABSOLUTE(path) &&
        box_file_exe_dir(dir, sizeof(dir)))
    {
        result = box_file_search(dir, path);
    }

    return result;
}

/** Order two folder entries by name.
 *
 * @param a The first entry
 * @param b The second entry
 * @return Below, at or above 0 as a sorts before, with or after b
 */
static int box_file_entry_compare(
    const void *a,
    const void *b)
{
    return strcmp(((const box_file_entry_t*)a)->name, ((const box_file_entry_t*)b)->name);
}

/** Add an entry of a folder to a list, unless it is hidden.
 *
 * @param dir The folder
 * @param name Name of the entry
 * @param entries The list
 */
static void box_file_list_add(
    const char *dir,
    const char *name,
    ecs_vec_t *entries)
{
    char *path = NULL;
    struct stat st;
    box_file_entry_t *entry;
    if (name[0] == '.') {
        goto done;
    }

    path = flecs_asprintf("%s/%s", dir, name);
    if (stat(path, &st)) {
        goto done;
    }

    entry = ecs_vec_append_t(NULL, entries, box_file_entry_t);
    entry->name = ecs_os_strdup(name);
    entry->dir = S_ISDIR(st.st_mode) != 0;
    entry->size = entry->dir ? 0 : (int64_t)st.st_size;
done:
    ecs_os_free(path);
}

bool box_file_list(
    const char *path,
    ecs_vec_t *entries)
{
    bool result = false;
#ifdef _WIN32
    struct _finddata_t data;
    char *pattern = flecs_asprintf("%s/*", path);
    intptr_t handle = _findfirst(pattern, &data);
    ecs_os_free(pattern);
    if (handle == -1) {
        goto done;
    }

    do {
        box_file_list_add(path, data.name, entries);
    } while (!_findnext(handle, &data));

    _findclose(handle);
#else
    DIR *dir = opendir(path);
    struct dirent *entry;
    if (!dir) {
        goto done;
    }

    while ((entry = readdir(dir))) {
        box_file_list_add(path, entry->d_name, entries);
    }

    closedir(dir);
#endif
    result = true;
    if (ecs_vec_count(entries)) {
        qsort(ecs_vec_first(entries), (size_t)ecs_vec_count(entries),
            sizeof(box_file_entry_t), box_file_entry_compare);
    }

done:
    return result;
}

void box_file_list_free(
    ecs_vec_t *entries)
{
    box_file_entry_t *list = ecs_vec_first(entries);
    int32_t i, count = ecs_vec_count(entries);
    for (i = 0; i < count; i ++) {
        ecs_os_free(list[i].name);
    }

    ecs_vec_fini_t(NULL, entries, box_file_entry_t);
}

void* box_file_read(
    const char *path,
    int64_t max,
    int64_t *size)
{
    char *result = NULL;
    int64_t len = -1;
    struct stat st;
    FILE *f = NULL;
    if (!path || stat(path, &st) || !S_ISREG(st.st_mode)) {
        goto done;
    }

    f = fopen(path, "rb");
    len = f ? (int64_t)st.st_size : -1;
    if (!f || (max > 0 && len > max)) {
        goto close;
    }

    result = ecs_os_malloc((ecs_size_t)len + 1);
    if (fread(result, 1, (size_t)len, f) != (size_t)len) {
        ecs_os_free(result);
        result = NULL;
        len = -1;
        goto close;
    }

    result[len] = '\0';
close:
    if (f) {
        fclose(f);
    }

done:
    if (size) {
        *size = len;
    }

    return result;
}

/** Free a file and its list of watchers.
 *
 * @param file The file
 */
static void box_watch_file_free(
    box_watch_file_t *file)
{
    ecs_vec_fini_t(NULL, &file->watchers, box_watch_ref_t);
    ecs_os_free(file->path);
    ecs_os_free(file);
}

/** Find the distinct file of a path.
 *
 * @param w The registry
 * @param path The path
 * @param hash Hash of the path
 * @return The file, NULL when the registry does not watch the path
 */
static box_watch_file_t* box_watch_file_find(
    const box_file_watch_t *w,
    const char *path,
    uint64_t hash)
{
    box_watch_file_t *result = ecs_map_get_deref(&w->paths, box_watch_file_t, hash);
    while (result && strcmp(result->path, path)) {
        result = result->next;
    }

    return result;
}

/** Drop an owner from the watchers of a file, and the file once nobody watches it anymore.
 *
 * @param w The registry
 * @param file The file
 * @param kind Index of the kind of the owner
 * @param owner The owner entity
 */
static void box_watch_file_release(
    box_file_watch_t *w,
    box_watch_file_t *file,
    int32_t kind,
    ecs_entity_t owner)
{
    int32_t i;
    box_watch_ref_t *refs = ecs_vec_first(&file->watchers);
    for (i = 0; i < ecs_vec_count(&file->watchers); i ++) {
        if (refs[i].kind == kind && refs[i].owner == owner) {
            ecs_vec_remove_t(&file->watchers, box_watch_ref_t, i);
            break;
        }
    }

    if (ecs_vec_count(&file->watchers)) {
        goto done;
    }

    ecs_map_val_t *head = ecs_map_get(&w->paths, file->hash);
    box_watch_file_t *prev = NULL, *cur = (box_watch_file_t*)(uintptr_t)*head;
    while (cur != file) {
        prev = cur;
        cur = cur->next;
    }

    if (prev) {
        prev->next = file->next;
    } else if (file->next) {
        *head = (ecs_map_val_t)(uintptr_t)file->next;
    } else {
        ecs_map_remove(&w->paths, file->hash);
    }

    w->file_count --;
    w->revision ++;
    if (file->queued) {
        w->queued --;
    }

    box_watch_file_free(file);
done:
    return;
}

/** Free the files of an owner, releasing the distinct files nobody watches anymore.
 *
 * @param w The registry
 * @param kind Index of the kind of the owner
 * @param owner The owner entity
 * @param o The files of the owner
 */
static void box_watch_owner_free(
    box_file_watch_t *w,
    int32_t kind,
    ecs_entity_t owner,
    box_watch_owner_t *o)
{
    int32_t i;
    box_watch_entry_t *entries = ecs_vec_first(&o->entries);
    for (i = 0; i < ecs_vec_count(&o->entries); i ++) {
        box_watch_file_release(w, entries[i].file, kind, owner);
    }

    ecs_vec_fini_t(NULL, &o->entries, box_watch_entry_t);
    ecs_os_free(o);
}

/** Free a pass.
 *
 * @param pass The pass
 */
static void box_watch_pass_free(
    box_watch_pass_t *pass)
{
    int32_t i;
    char **paths = ecs_vec_first(&pass->paths);
    for (i = 0; i < ecs_vec_count(&pass->paths); i ++) {
        ecs_os_free(paths[i]);
    }

    ecs_vec_fini_t(NULL, &pass->paths, char*);
    ecs_vec_fini_t(NULL, &pass->stamps, box_file_stamp_t);
    ecs_os_free(pass);
}

/** Free a registry.
 *
 * @param ptr The registry
 */
static void box_file_watch_free(
    void *ptr)
{
    box_file_watch_t *w = ptr;
    int32_t i;
    box_watch_kind_t *kinds = ecs_vec_first(&w->kinds);
    for (i = 0; i < ecs_vec_count(&w->kinds); i ++) {
        ecs_map_iter_t it = ecs_map_iter(&kinds[i].owners);
        while (ecs_map_next(&it)) {
            box_watch_owner_t *o = ecs_map_ptr(&it);
            ecs_vec_fini_t(NULL, &o->entries, box_watch_entry_t);
            ecs_os_free(o);
        }

        ecs_map_fini(&kinds[i].owners);
        ecs_os_free(kinds[i].name);
    }

    ecs_map_iter_t it = ecs_map_iter(&w->paths);
    while (ecs_map_next(&it)) {
        box_watch_file_t *file = ecs_map_ptr(&it), *next;
        for (; file; file = next) {
            next = file->next;
            box_watch_file_free(file);
        }
    }

    if (w->spare) {
        box_watch_pass_free(w->spare);
    }

    ecs_map_fini(&w->paths);
    ecs_vec_fini_t(NULL, &w->kinds, box_watch_kind_t);
    ecs_vec_fini_t(NULL, &w->notify, box_watch_ref_t);
    ecs_os_free(w->last);
    ecs_os_free(w);
}

/** Get the registry of a world.
 *
 * @param world The world or a stage
 * @return The registry, NULL when box.app is not imported or the world is being deleted
 */
static box_file_watch_t* box_file_watch_get(
    const ecs_world_t *world)
{
    const FileWatchRegistry *r = ecs_id(FileWatchRegistry) && !ecs_is_fini(world)
        ? ecs_singleton_get(world, FileWatchRegistry)
        : NULL;

    return r ? r->watch : NULL;
}

/** Get a kind of the registry.
 *
 * @param w The registry, may be NULL
 * @param kind Id of the kind
 * @return The kind, NULL when the id is unknown
 */
static box_watch_kind_t* box_watch_kind_get(
    box_file_watch_t *w,
    int32_t kind)
{
    return w && kind > 0 && kind <= ecs_vec_count(&w->kinds)
        ? ecs_vec_get_t(&w->kinds, box_watch_kind_t, kind - 1)
        : NULL;
}

int32_t box_file_watch_kind(
    ecs_world_t *world,
    const char *name,
    box_file_changed_t changed,
    void *ctx)
{
    box_file_watch_t *w = box_file_watch_get(world);
    int32_t result = 0;
    if (!w) {
        goto done;
    }

    box_watch_kind_t *kind = ecs_vec_append_t(NULL, &w->kinds, box_watch_kind_t);
    kind->name = ecs_os_strdup(name);
    kind->changed = changed;
    kind->ctx = ctx;
    ecs_map_init(&kind->owners, NULL);
    result = ecs_vec_count(&w->kinds);
done:
    return result;
}

void box_file_watch_add(
    ecs_world_t *world,
    int32_t kind,
    ecs_entity_t owner,
    const char *path,
    const box_file_stamp_t *stamp)
{
    box_file_watch_t *w = box_file_watch_get(world);
    box_watch_kind_t *k = box_watch_kind_get(w, kind);
    int32_t i;
    if (!k || !owner || !path) {
        goto done;
    }

    box_watch_owner_t *o = ecs_map_get_deref(&k->owners, box_watch_owner_t, owner);
    if (!o) {
        o = ecs_os_calloc_t(box_watch_owner_t);
        ecs_vec_init_t(NULL, &o->entries, box_watch_entry_t, 0);
        ecs_map_insert_ptr(&k->owners, owner, o);
    }

    uint64_t hash = box_hash_bytes(BOX_HASH_SEED, path, ecs_os_strlen(path));
    box_watch_file_t *file = box_watch_file_find(w, path, hash);
    box_watch_entry_t *entries = ecs_vec_first(&o->entries);
    for (i = 0; file && i < ecs_vec_count(&o->entries); i ++) {
        if (entries[i].file == file) {
            entries[i].stamp = *stamp;
            goto queue;
        }
    }

    if (!file) {
        file = ecs_os_calloc_t(box_watch_file_t);
        file->path = ecs_os_strdup(path);
        file->hash = hash;
        file->stamp = *stamp;
        ecs_vec_init_t(NULL, &file->watchers, box_watch_ref_t, 0);
        ecs_map_val_t *head = ecs_map_ensure(&w->paths, hash);
        file->next = (box_watch_file_t*)(uintptr_t)*head;
        *head = (ecs_map_val_t)(uintptr_t)file;
        w->file_count ++;
        w->revision ++;
    }

    box_watch_ref_t *ref = ecs_vec_append_t(NULL, &file->watchers, box_watch_ref_t);
    ref->kind = kind - 1;
    ref->owner = owner;
    box_watch_entry_t *entry = ecs_vec_append_t(NULL, &o->entries, box_watch_entry_t);
    entry->file = file;
    entry->stamp = *stamp;
queue:
    if (!file->queued && !box_file_stamp_equals(stamp, &file->stamp)) {
        file->queued = true;
        w->queued ++;
    }
done:
    return;
}

void box_file_watch_clear(
    ecs_world_t *world,
    int32_t kind,
    ecs_entity_t owner)
{
    box_file_watch_t *w = box_file_watch_get(world);
    box_watch_kind_t *k = box_watch_kind_get(w, kind);
    box_watch_owner_t *o = k
        ? ecs_map_get_deref(&k->owners, box_watch_owner_t, owner)
        : NULL;
    if (o) {
        ecs_map_remove(&k->owners, owner);
        box_watch_owner_free(w, kind - 1, owner, o);
    }
}

/** Queue an owner to be told about a change once, however many of its files changed.
 *
 * @param w The registry
 * @param kind Index of the kind
 * @param owner The owner entity
 */
static void box_watch_queue(
    box_file_watch_t *w,
    int32_t kind,
    ecs_entity_t owner)
{
    int32_t i;
    box_watch_ref_t *queued = ecs_vec_first(&w->notify);
    for (i = 0; i < ecs_vec_count(&w->notify); i ++) {
        if (queued[i].kind == kind && queued[i].owner == owner) {
            goto done;
        }
    }

    box_watch_ref_t *n = ecs_vec_append_t(NULL, &w->notify, box_watch_ref_t);
    n->kind = kind;
    n->owner = owner;
done:
    return;
}

/** Queue the owners of a file whose entry differs from the stamp of its last check.
 *
 * Only the watchers of the file are visited, so a pass walks no owner of an unchanged file.
 *
 * @param w The registry
 * @param file The file
 */
static void box_watch_collect(
    box_file_watch_t *w,
    box_watch_file_t *file)
{
    int32_t i, j;
    box_watch_ref_t *refs = ecs_vec_first(&file->watchers);
    for (i = 0; i < ecs_vec_count(&file->watchers); i ++) {
        box_watch_kind_t *k = ecs_vec_get_t(&w->kinds, box_watch_kind_t, refs[i].kind);
        box_watch_owner_t *o = ecs_map_get_deref(&k->owners, box_watch_owner_t,
            refs[i].owner);
        box_watch_entry_t *entries = o ? ecs_vec_first(&o->entries) : NULL;
        for (j = 0; o && j < ecs_vec_count(&o->entries); j ++) {
            bool same = entries[j].file != file ||
                box_file_stamp_equals(&entries[j].stamp, &file->stamp);
            if (same) {
                continue;
            }

            entries[j].stamp = file->stamp;
            box_watch_queue(w, refs[i].kind, refs[i].owner);
        }
    }
}

/** Free a pass that the registry did not keep, the ctx_free of its job.
 *
 * @param ctx The pass
 */
static void box_watch_pass_drop(
    void *ctx)
{
    box_watch_pass_t *pass = ctx;
    if (!pass->kept) {
        box_watch_pass_free(pass);
    }
}

/** Take the pass the registry kept, or a new one, with the paths of every watched file. The
 * paths are copied again only when the distinct files changed.
 *
 * @param w The registry
 * @return The pass
 */
static box_watch_pass_t* box_watch_pass_take(
    box_file_watch_t *w)
{
    box_watch_pass_t *result = w->spare;
    int32_t i;
    if (!result) {
        result = ecs_os_calloc_t(box_watch_pass_t);
        ecs_vec_init_t(NULL, &result->paths, char*, w->file_count);
        ecs_vec_init_t(NULL, &result->stamps, box_file_stamp_t, w->file_count);
        result->revision = w->revision - 1;
    }

    w->spare = NULL;
    result->kept = false;
    if (result->revision != w->revision) {
        char **paths = ecs_vec_first(&result->paths);
        for (i = 0; i < ecs_vec_count(&result->paths); i ++) {
            ecs_os_free(paths[i]);
        }

        ecs_vec_clear(&result->paths);
        ecs_map_iter_t it = ecs_map_iter(&w->paths);
        while (ecs_map_next(&it)) {
            box_watch_file_t *file;
            for (file = ecs_map_ptr(&it); file; file = file->next) {
                *ecs_vec_append_t(NULL, &result->paths, char*) = ecs_os_strdup(file->path);
            }
        }

        result->revision = w->revision;
    }

    ecs_vec_set_count_t(NULL, &result->stamps, box_file_stamp_t,
        ecs_vec_count(&result->paths));

    return result;
}

/** Stat the files of a pass, the work of its job.
 *
 * @param ctx The pass
 */
static void box_watch_pass_run(
    void *ctx)
{
    box_watch_pass_t *pass = ctx;
    int32_t i;
    char **paths = ecs_vec_first(&pass->paths);
    box_file_stamp_t *stamps = ecs_vec_first(&pass->stamps);
    for (i = 0; i < ecs_vec_count(&pass->paths); i ++) {
        box_file_stamp(paths[i], &stamps[i]);
    }
}

/** Apply the stamps of a finished pass, the completion of its job: record the changed files
 * and queue their owners, and the owners of queued files whose entry differs. A file nobody
 * watches anymore is skipped.
 *
 * @param world The world
 * @param ctx The pass
 */
static void box_watch_pass_apply(
    ecs_world_t *world,
    void *ctx)
{
    box_watch_pass_t *pass = ctx;
    box_file_watch_t *w = box_file_watch_get(world);
    int32_t i;
    if (!w) {
        goto done;
    }

    char **paths = ecs_vec_first(&pass->paths);
    box_file_stamp_t *stamps = ecs_vec_first(&pass->stamps);
    for (i = 0; i < ecs_vec_count(&pass->paths); i ++) {
        box_watch_file_t *file = box_watch_file_find(w, paths[i],
            box_hash_bytes(BOX_HASH_SEED, paths[i], ecs_os_strlen(paths[i])));
        bool collect = file && file->queued;
        if (!file) {
            continue;
        }

        if (!box_file_stamp_equals(&stamps[i], &file->stamp)) {
            file->stamp = stamps[i];
            w->changes ++;
            ecs_os_free(w->last);
            w->last = ecs_os_strdup(file->path);
            ecs_trace("file watch: '%s' changed%s", file->path,
                stamps[i].sec < 0 ? ", it is missing" : "");
            collect = true;
        }

        if (file->queued) {
            file->queued = false;
            w->queued --;
        }

        if (collect) {
            box_watch_collect(w, file);
        }
    }

    w->running = false;
    w->passes ++;
    pass->kept = true;
    w->spare = pass;
done:
    return;
}

/** Start a pass over every watched file: a job, or inline before this returns at interval 0,
 * without files or when the job cannot be queued.
 *
 * @param world The world
 * @param w The registry
 * @param interval FileWatch.interval
 */
static void box_watch_pass_start(
    ecs_world_t *world,
    box_file_watch_t *w,
    float interval)
{
    box_watch_pass_t *pass = box_watch_pass_take(w);
    w->since = 0;
    w->running = true;
    if (interval <= 0 || !w->file_count || box_job_submit(world, &(box_job_desc_t){
        .work = box_watch_pass_run,
        .complete = box_watch_pass_apply,
        .ctx_free = box_watch_pass_drop,
        .ctx = pass,
        .group = w->group
    }))
    {
        box_watch_pass_run(pass);
        box_watch_pass_apply(world, pass);
    }
}

/** Start the next pass when one is due, tell the owners of the changed files and update
 * FileWatchStatus when a pass was applied or the number of files changed.
 *
 * @param it The iterator of the system
 */
static void BoxFileWatchPoll(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_file_watch_t *w = box_file_watch_get(world);
    const FileWatch *settings = ecs_singleton_get(world, FileWatch);
    float interval = settings ? settings->interval : BOX_FILE_WATCH_INTERVAL;
    const App *app = ecs_singleton_get(world, App);
    int32_t i;
    if (!w || interval < 0 || (app && app->benchmark)) {
        goto done;
    }

    if (w->since >= 0) {
        w->since += (double)ecs_get_world_info(world)->delta_time_raw;
    }

    bool due = w->since < 0 || w->since >= (double)interval || w->queued;
    if (!w->running && due) {
        box_watch_pass_start(world, w, interval);
    }

    const FileWatchStatus *current = ecs_singleton_get(world, FileWatchStatus);
    FileWatchStatus *status = current && (w->passes || current->files != w->file_count)
        ? ecs_singleton_get_mut(world, FileWatchStatus)
        : NULL;
    if (status) {
        status->files = w->file_count;
        status->polls += w->passes;
        status->changes += w->changes;
        if (w->last) {
            ecs_os_free(status->last);
            status->last = w->last;
            w->last = NULL;
        }

        ecs_singleton_modified(world, FileWatchStatus);
    }

    w->passes = 0;
    w->changes = 0;
    for (i = 0; i < ecs_vec_count(&w->notify); i ++) {
        box_watch_ref_t *n = ecs_vec_get_t(&w->notify, box_watch_ref_t, i);
        box_watch_kind_t *kind = ecs_vec_get_t(&w->kinds, box_watch_kind_t, n->kind);
        ecs_dbg("file watch: %s %u reloads", kind->name, (uint32_t)n->owner);
        kind->changed(world, kind->ctx, n->owner);
    }

    ecs_vec_clear(&w->notify);
done:
    return;
}

void box_file_watch_init(
    ecs_world_t *world)
{
    ECS_COMPONENT_DEFINE(world, FileWatchRegistry);
    box_state_hooks(world, FileWatchRegistry, box_file_watch_free);

    box_file_watch_t *w = ecs_os_calloc_t(box_file_watch_t);
    ecs_vec_init_t(NULL, &w->kinds, box_watch_kind_t, 0);
    ecs_map_init(&w->paths, NULL);
    ecs_vec_init_t(NULL, &w->notify, box_watch_ref_t, 0);
    w->since = -1;
    w->group = box_job_group_init(world, &(box_job_group_desc_t){
        .name = "file watch",
        .headless_wait = BOX_FILE_WATCH_HEADLESS_WAIT
    });
    ecs_singleton_ensure(world, FileWatchRegistry)->watch = w;

    ecs_singleton_set(world, FileWatch, { .interval = BOX_FILE_WATCH_INTERVAL });
    ecs_singleton_set(world, FileWatchStatus, {0});

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "FileWatchPoll" }),
        .phase = EcsOnStore,
        .run = BoxFileWatchPoll
    });
}
