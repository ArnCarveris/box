/**
 * @file std/std.c
 * @brief Registers the box.std module: the script library of string methods, reflection, file
 * and color functions.
 */

#define BOX_STD_IMPL
#include "std.h"

const char* box_std_arg_str(
    const ecs_value_t *argv,
    int32_t index)
{
    const char *result = *(char**)argv[index].ptr;

    return result ? result : "";
}

void BoxStdImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxStd);
    ECS_IMPORT(world, BoxTypes);
    ECS_IMPORT(world, BoxApp);

    ecs_set_name_prefix(world, "Std");
    ECS_META_COMPONENT(world, StdFile);
    box_owned_hooks(world, StdFile, BOX_OWNED_STR(StdFile, name), BOX_OWNED_STR(StdFile, path));
    ECS_META_COMPONENT(world, StdField);
    box_owned_hooks(world, StdField, BOX_OWNED_STR(StdField, name),
        BOX_OWNED_STR(StdField, kind));
    ECS_META_COMPONENT(world, StdHsv);
    ECS_META_COMPONENT(world, StdHsl);
    ecs_set_name_prefix(world, NULL);

    box_std_string_init(world);
    box_std_reflect_init(world);
    box_std_fs_init(world);
    box_std_color_init(world);
}
