/**
 * @file fps/commands.h
 * @brief The commands of box.fps: the fps, load and GPU stats panels and the frame timing.
 */

#ifndef BOX_FPS_COMMANDS_H
#define BOX_FPS_COMMANDS_H

#include <box.h>

/** Register the fps, load, gpu_stats and frames commands.
 *
 * @param world The world
 */
void box_fps_commands_init(
    ecs_world_t *world);

#endif
