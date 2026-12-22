/**
 * @file curve/functions.h
 * @brief The script functions of box.curve that read and edit the curves of components.
 */

#ifndef BOX_CURVE_FUNCTIONS_H
#define BOX_CURVE_FUNCTIONS_H

#include <box.h>

/** Register the script functions of box.curve in the scope of the module.
 *
 * keys and samples read a list of keys of a curve member of a component of an entity, insert,
 * move and erase return the list after an edit as script text, for a member assignment.
 *
 * @param world The world
 */
void box_curve_functions_init(
    ecs_world_t *world);

#endif
