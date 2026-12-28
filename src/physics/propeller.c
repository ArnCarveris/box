/**
 * @file physics/propeller.c
 * @brief Turns the propellers of bodies with the power of their engines.
 */

#include "physics.h"
#include <math.h>

/** Seconds a propeller takes to follow its engine */
#define BOX_PHYSICS_PROPELLER_LAG (0.25f)

/** Share of its highest spin from which on the water or air holds a propeller back */
#define BOX_PHYSICS_PROPELLER_SLOW (0.05f)

float box_physics_propeller_spin(
    const Propeller *propeller,
    float move,
    float ahead,
    float top,
    float spin,
    float twist,
    float dt)
{
    float power = fabsf(move) * propeller->power * (move < 0 ? propeller->reverse : 1);
    float used = twist * spin, aim;
    if (move != 0) {
        bool held = spin * move > 0 && fabsf(spin) > BOX_PHYSICS_PROPELLER_SLOW * top;
        aim = held && used > 0 ? fminf(fabsf(spin) * cbrtf(power / used), top) : top;
        aim = copysignf(aim, move);
    } else {
        float free = propeller->advance > 0 ? 2 * GLM_PIf * ahead / propeller->advance : 0;
        aim = glm_clamp(free, -top, top);
    }

    return spin + (aim - spin) * (1 - expf(-dt / BOX_PHYSICS_PROPELLER_LAG));
}
