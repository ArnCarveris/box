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

/** Get the include statements of a script file as its last declarations listing parsed it.
 *
 * @param world The world
 * @param file The script file, as the listing named it
 * @return The includes as written (char*), NULL when the listing did not parse the file
 */
const ecs_vec_t* box_asset_file_includes(
    const ecs_world_t *world,
    const char *file);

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

/** Copy an entity and its children under a parent.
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

/** Free a copy, not the entities it made.
 *
 * @param copy The copy
 */
void box_asset_copy_fini(
    box_asset_copy_t *copy);

/** Register the preview components, the preview function and the system that renders them.
 *
 * @param world The world
 */
void box_asset_preview_init(
    ecs_world_t *world);

#endif
