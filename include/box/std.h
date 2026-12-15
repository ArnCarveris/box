/**
 * @file box/std.h
 * @brief The script library of box: string methods, reflection and file functions for scripts.
 *
 * Module box.std. The methods are on the string type (name.lower(), path.ends_with(".flecs")),
 * the functions in the scopes box.std.str, box.std.reflect and box.std.fs.
 */

#ifndef BOX_STD_H
#define BOX_STD_H

#include "types.h"

#ifdef BOX_STD_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** An entry of a folder, what fs.list returns */
ECS_STRUCT(StdFile, {
    char *name;     /**< Name of the entry in its folder */
    char *path;     /**< The folder that was listed and the name, joined by a slash */
    bool dir;       /**< The entry is a folder */
    int64_t size;   /**< Bytes of a file, 0 for a folder */
});

/** A member of a struct type, what reflect.members returns */
ECS_STRUCT(StdField, {
    char *name;         /**< Name of the member */
    ecs_entity_t type;  /**< Type of the member, the element type of an inline array */
    char *kind;         /**< Kind of the type, as reflect.kind returns it */
    int32_t count;      /**< Elements of an inline array, 0 for a single value */
    bool ranged;        /**< The member has a value range */
    double min;         /**< Smallest value of the range */
    double max;         /**< Largest value of the range */
});

/** Register the box.std module.
 *
 * @param world The world
 */
void BoxStdImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
