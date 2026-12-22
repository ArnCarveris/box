/**
 * @file app/watch.h
 * @brief Finding, reading and stamping files, and the per-world registry of watched files that
 * box.app polls.
 *
 * Modules register the files their loads read under an owner entity; about once per
 * FileWatch.interval a box.jobs job stats the distinct files, and the poll tells only the owners
 * of a file that changed.
 */

#ifndef BOX_APP_WATCH_H
#define BOX_APP_WATCH_H

#include <box.h>

/** Modification time and size of a file, to see whether it changed */
typedef struct box_file_stamp_t {
    int64_t sec;    /**< Seconds of the modification time, -1 when the file is missing */
    int64_t nsec;   /**< Nanoseconds of the modification time */
    int64_t size;   /**< Bytes of the file */
} box_file_stamp_t;

/** Tells an owner that a file it watches changed, on the main thread during the poll.
 *
 * The owner keeps its files watched; it registers the files of the load it requests when that
 * load completes.
 *
 * @param world The world
 * @param ctx The context the kind was registered with
 * @param owner The owner entity
 */
typedef void (*box_file_changed_t)(
    ecs_world_t *world,
    void *ctx,
    ecs_entity_t owner);

/** Take the stamp of a file.
 *
 * @param path The file
 * @param stamp The stamp, with sec -1 when the file is missing
 */
void box_file_stamp(
    const char *path,
    box_file_stamp_t *stamp);

/** Compare two stamps.
 *
 * @param a The first stamp
 * @param b The second stamp
 * @return Whether the stamps are equal
 */
bool box_file_stamp_equals(
    const box_file_stamp_t *a,
    const box_file_stamp_t *b);

/** Find a file or folder: absolute, or relative to the working directory or one of its
 * ancestors.
 *
 * @param path The file
 * @return The path the file was found at, NULL when it was not found
 */
char* box_file_locate_cwd(
    const char *path);

/** Find a file or folder: absolute, relative to the working directory or one of its ancestors,
 * or relative to an ancestor of the folder of the executable.
 *
 * @param path The file
 * @return The path the file was found at, NULL when it was not found
 */
char* box_file_locate(
    const char *path);

/** Name a file as box names the files of a project, the one name that the script of a file,
 * App.scene and the editor agree on, whatever path names the file.
 *
 * The name is relative to the root of the project: the nearest of the working directory and its
 * ancestors with an etc folder, the working directory when none has one. A relative path names
 * the file box_file_locate_cwd finds, or a new file in the folder it finds.
 *
 * Separators become single slashes and "." and ".." components are resolved.
 *
 * @param path The file, absolute or relative
 * @return The name, the clean absolute path of a file outside the root or that the name would
 * not find, the clean path of a relative path that is not found, NULL for NULL
 */
char* box_file_relative(
    const char *path);

/** Read a file into memory, followed by a zero byte that the size does not count, so a text
 * file reads as a terminated string.
 *
 * @param path The file
 * @param max Most bytes of a file that is read, 0 for no limit
 * @param size Receives the bytes of the file, also when it is larger than max, -1 when it cannot
 * be read; NULL to ignore
 * @return The bytes allocated with ecs_os_malloc, NULL when the file cannot be read or is larger
 * than max
 */
void* box_file_read(
    const char *path,
    int64_t max,
    int64_t *size);

/** An entry of a folder */
typedef struct box_file_entry_t {
    char *name;     /**< Name of the entry in its folder, owned */
    bool dir;       /**< The entry is a folder */
    int64_t size;   /**< Bytes of a file, 0 for a folder */
} box_file_entry_t;

/** List the entries of a folder by name, without the entries . and .. and the hidden entries
 * whose name starts with a dot.
 *
 * @param path The folder
 * @param entries An initialized vector of box_file_entry_t that receives the entries, freed
 * with box_file_list_free
 * @return Whether the folder was read
 */
bool box_file_list(
    const char *path,
    ecs_vec_t *entries);

/** Free the entries of box_file_list and the vector.
 *
 * @param entries The entries
 */
void box_file_list_free(
    ecs_vec_t *entries);

/** Register a kind of owner, such as the textures or the shaders of a world.
 *
 * @param world The world
 * @param name Name of the kind, for traces
 * @param changed Called for an owner of the kind whose watched file changed
 * @param ctx Passed to changed, must outlive the polls of the world
 * @return Id of the kind, 0 when box.app is not imported
 */
int32_t box_file_watch_kind(
    ecs_world_t *world,
    const char *name,
    box_file_changed_t changed,
    void *ctx);

/** Watch a file for an owner, next to the files it already watches.
 *
 * @param world The world or a stage
 * @param kind Id of the kind of the owner
 * @param owner The owner entity
 * @param path The file as it was read, the path the locate found
 * @param stamp Stamp of the file taken before it was read; when it differs from the stamp of
 * the last check, the next pass starts without waiting for the interval and tells the owners
 * that saw another stamp
 */
void box_file_watch_add(
    ecs_world_t *world,
    int32_t kind,
    ecs_entity_t owner,
    const char *path,
    const box_file_stamp_t *stamp);

/** Stop watching the files of an owner.
 *
 * @param world The world or a stage
 * @param kind Id of the kind of the owner
 * @param owner The owner entity
 */
void box_file_watch_clear(
    ecs_world_t *world,
    int32_t kind,
    ecs_entity_t owner);

/** Register FileWatch, FileWatchStatus and the poll of box.app.
 *
 * @param world The world
 */
void box_file_watch_init(
    ecs_world_t *world);

#endif
