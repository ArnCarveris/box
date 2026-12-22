/**
 * @file asset/asset.h
 * @brief The parts of box.asset: the declarations of the script files (declarations.c), the
 * copy of an instance into the scene of a preview (copy.c) and the previews (preview.c).
 */

#ifndef BOX_ASSET_INTERNAL_H
#define BOX_ASSET_INTERNAL_H

#include <box.h>
#include "../app/watch.h"
#include "../std/std.h"

/** Get the include statements of a script file, as a declarations listing parsed it, parsed
 * again when the file changed on disk since.
 *
 * @param world The world
 * @param file The script file, as a listing names it
 * @param located The file as it is found from the working directory
 * @return The includes as written (char*), NULL when the file is not found
 */
const ecs_vec_t* box_asset_file_includes(
    ecs_world_t *world,
    const char *file,
    const char *located);

/** Register the cache of the declarations and the declarations function.
 *
 * @param world The world
 */
void box_asset_declarations_init(
    ecs_world_t *world);

/** A copy of a hierarchy of one world into another, or into another place of its own world.
 *
 * The copies have the components of the box modules that draw, the components of the bases of
 * an instance flattened into it: no IsA, no template and no game component is copied, so the
 * copy draws as the source does and nothing else in the world treats it as the source.
 */
typedef struct box_asset_copy_t {
    ecs_world_t *src;       /**< World of the source */
    ecs_world_t *dst;       /**< World of the copy, src for a copy in the same world */
    ecs_entity_t refs;      /**< Parent in dst of the copies of the entities the source refers
                             *   to outside of it, for a copy into another world */
    ecs_map_t map;          /**< Entity in src to its copy in dst */
    ecs_vec_t queue;        /**< ecs_entity_t pairs src, dst whose components are not copied */
    ecs_map_t kinds;        /**< Component in src to its component in dst, 0 when not copied */
    ecs_vec_t textures;     /**< ecs_entity_t, entities of dst the copy refers to that load */
} box_asset_copy_t;

/** Start a copy.
 *
 * @param copy The copy
 * @param src World of the source
 * @param dst World of the copy
 * @param refs Parent in dst of the copies of referred entities, used when the worlds differ
 */
void box_asset_copy_init(
    box_asset_copy_t *copy,
    ecs_world_t *src,
    ecs_world_t *dst,
    ecs_entity_t refs);

/** Make the copies of an entity and its children under a parent, whose components
 * box_asset_copy_step copies.
 *
 * @param copy The copy
 * @param src The source entity
 * @param parent Parent of the copy in dst
 * @return The copy
 */
ecs_entity_t box_asset_copy_tree(
    box_asset_copy_t *copy,
    ecs_entity_t src,
    ecs_entity_t parent);

/** Copy the components of the next copies a copy made, and make the copies of the entities
 * outside of the source they refer to.
 *
 * @param copy The copy
 * @param count Most entities whose components are copied
 * @return Whether every copy has its components
 */
bool box_asset_copy_step(
    box_asset_copy_t *copy,
    int32_t count);

/** Count an entity and the entities under it, up to a most.
 *
 * @param world The world
 * @param root The entity
 * @param max The most that is counted exactly
 * @return The count, more than max when the hierarchy has more
 */
int32_t box_asset_copy_count(
    const ecs_world_t *world,
    ecs_entity_t root,
    int32_t max);

/** Free a copy, not the entities it made.
 *
 * @param copy The copy
 */
void box_asset_copy_fini(
    box_asset_copy_t *copy);

/** The files a script file is loaded after, to evaluate it as the scene that includes it does */
typedef struct box_asset_context_t {
    char *host;             /**< The file whose includes are loaded, the file itself when no file
                             *   includes it */
    ecs_vec_t loads;        /**< char*, the files to load in order, the file itself last */
    ecs_vec_t deps;         /**< char*, the files the context was found from */
    ecs_vec_t stamps;       /**< box_file_stamp_t of each of deps when it was found */
    uint64_t hash;          /**< Hash of the code of the loads before the file */
} box_asset_context_t;

/** The world of the previews of declarations the world did not load */
typedef struct box_asset_eval_t {
    ecs_world_t *world;     /**< The world, NULL until a preview needs it */
    char *host;             /**< Host of the context of the files it loaded, NULL for none */
    ecs_vec_t files;        /**< char*, the files it loaded, in order */
    ecs_vec_t errors;       /**< char*, what the load of each of the files logged, or NULL */
    ecs_vec_t scripts;      /**< ecs_entity_t, the script of each of the files */
    bool fresh;             /**< It loaded the files of no other host */
    int32_t idle;           /**< Frames since a preview used it */
} box_asset_eval_t;

/** Start keeping what the world of the previews logs out of the log of the application: its
 * output and the errors a script reports past a capture of the output.
 *
 * @param errors Receives the reported errors, initialized here
 */
void box_asset_log_start(
    ecs_vec_t *errors);

/** Stop keeping what the world of the previews logs.
 *
 * @param errors The errors of box_asset_log_start, freed here
 * @return What was logged, else the first reported error, NULL for nothing
 */
char* box_asset_log_stop(
    ecs_vec_t *errors);

/** Get the context of a script file, found again when a file it was found from changed.
 *
 * @param world The world
 * @param contexts Map of the hash of a file to its box_asset_context_t*, that keeps it
 * @param file The file
 * @return The context
 */
const box_asset_context_t* box_asset_context_get(
    ecs_world_t *world,
    ecs_map_t *contexts,
    const char *file);

/** Free the contexts of a map and the map.
 *
 * @param contexts Map of the hash of a file to its box_asset_context_t*
 */
void box_asset_contexts_fini(
    ecs_map_t *contexts);

/** Watch the files a context was found from, other than the file whose context it is.
 *
 * @param world The world
 * @param watch Kind of the file watch
 * @param ctx The context
 * @param e The owner of the watch
 */
void box_asset_context_watch(
    ecs_world_t *world,
    int32_t watch,
    const box_asset_context_t *ctx,
    ecs_entity_t e);

/** Do the next step of loading a file and its context into the world of the previews: create
 * the world, unload the files of the context of another host, or load the next file.
 *
 * @param ev The world of the previews, whose vectors are initialized
 * @param ctx The context of the file, whose last load is the file
 * @return Whether the world loaded the file and its context, false when it did a step
 */
bool box_asset_eval_step(
    box_asset_eval_t *ev,
    const box_asset_context_t *ctx);

/** Get what the load of a file into the world of the previews logged.
 *
 * @param ev The world of the previews
 * @param file The file
 * @return The log, NULL when the load logged nothing or the world did not load the file
 */
const char* box_asset_eval_error(
    const box_asset_eval_t *ev,
    const char *file);

/** Free the world of the previews and forget the files it loaded, so the next step creates it.
 *
 * @param ev The world of the previews
 */
void box_asset_eval_free(
    box_asset_eval_t *ev);

/** Free the world of the previews and its vectors.
 *
 * @param ev The world of the previews
 */
void box_asset_eval_fini(
    box_asset_eval_t *ev);

/** Register the preview components, the preview function and the system that renders them.
 *
 * @param world The world
 */
void box_asset_preview_init(
    ecs_world_t *world);

#endif
