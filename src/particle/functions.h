/**
 * @file particle/functions.h
 * @brief The script functions of box.particle that read and edit the gradients of components.
 */

#ifndef BOX_PARTICLE_FUNCTIONS_H
#define BOX_PARTICLE_FUNCTIONS_H

#include <box.h>

/** Register the script functions of box.particle in the scope of the module: gradient_keys and
 * gradient_samples read a list of keys of a gradient member of a component, gradient_insert,
 * gradient_move and gradient_erase return the list after an edit as script text.
 *
 * curve_default gives the value of a curve member without keys, box_particle_curve_default.
 *
 * @param world The world
 */
void box_particle_functions_init(
    ecs_world_t *world);

#endif
