/**
 * @file std/std.h
 * @brief The functions the sources of the box.std module share.
 */

#ifndef BOX_STD_INTERNAL_H
#define BOX_STD_INTERNAL_H

#include <box.h>

/** Get the vector type of an element type that script expressions use, such as string[].
 *
 * @param world The world
 * @param elem_type The element type
 * @return The vector type
 */
ecs_entity_t flecs_script_vector_type(
    ecs_world_t *world,
    ecs_entity_t elem_type);

/** Get a string argument of a function.
 *
 * @param argv The arguments
 * @param index Index of the argument
 * @return The string, empty for a null string
 */
const char* box_std_arg_str(
    const ecs_value_t *argv,
    int32_t index);

/** Register the string methods and the functions of box.std.str.
 *
 * @param world The world
 */
void box_std_string_init(
    ecs_world_t *world);

/** Register the functions of box.std.reflect.
 *
 * @param world The world
 */
void box_std_reflect_init(
    ecs_world_t *world);

/** Register the functions of box.std.fs.
 *
 * @param world The world
 */
void box_std_fs_init(
    ecs_world_t *world);

/** Register the functions of box.std.color.
 *
 * @param world The world
 */
void box_std_color_init(
    ecs_world_t *world);

#endif
