/**
 * @file types/play.h
 * @brief Play sessions of the box.types module.
 */

#ifndef BOX_TYPES_PLAY_H
#define BOX_TYPES_PLAY_H

#include <box.h>

/** Register the system that starts and stops Play sessions. Call it before the game clock
 * system, so that a session starts and stops before the game time of a frame.
 *
 * @param world The world
 */
void box_types_play_init(
    ecs_world_t *world);

#endif
