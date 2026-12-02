/**
 * @file command/command.h
 * @brief Registration of the box commands and the helpers that the commands of every module
 * share.
 */

#ifndef BOX_COMMAND_INTERNAL_H
#define BOX_COMMAND_INTERNAL_H

#include <box.h>
#include "../app/app.h"

/** State argument of an on/off command such as edit or audio.mute, box.command.Switch */
typedef enum box_cmd_switch_t {
    BoxCmdSwitchOff = 0,   /**< Turn off */
    BoxCmdSwitchOn = 1,    /**< Turn on */
    BoxCmdSwitchToggle = 2 /**< Flip the current state, also when no argument is given */
} box_cmd_switch_t;

extern ECS_COMPONENT_DECLARE(box_cmd_switch_t);

/** Get a Switch argument of a command.
 *
 * @param argc Number of arguments
 * @param argv The arguments
 * @param index Index of the argument
 * @return The state, BoxCmdSwitchToggle when the argument is missing
 */
box_cmd_switch_t box_cmd_switch_arg(
    int32_t argc,
    const ecs_value_t *argv,
    int32_t index);

/** Get the new state of a switch.
 *
 * @param state On, off or toggle
 * @param current The current state, which a toggle inverts
 * @return The new state
 */
bool box_cmd_switch_apply(
    box_cmd_switch_t state,
    bool current);

/** Register a command as a script function in box.command.commands.
 *
 * @param world The world
 * @param brief One line description, stored as the doc brief that help lists
 * @param desc The function, its parent box.command.commands when it has none
 * @return The function entity
 */
ecs_entity_t box_command_register(
    ecs_world_t *world,
    const char *brief,
    ecs_function_desc_t desc);

/** Get the scope of the session that runs the current command.
 *
 * @param world The world
 * @return The scope, 0 for the root or outside of a command
 */
ecs_entity_t box_command_scope(
    const ecs_world_t *world);

/** Register the logs command, which lists the messages the log tap of box.app keeps.
 *
 * @param world The world
 */
void box_logs_init(
    ecs_world_t *world);

/** Create a resource in the session of the command that runs, in the resource folder of the
 * process, and get its file.
 *
 * @param world The world
 * @param content_type The content type, such as "audio/wav"
 * @param resource Receives the resource
 * @return The file, which the caller frees; NULL with an error logged outside of a session,
 * NULL in the browser
 */
char* box_command_resource(
    ecs_world_t *world,
    const char *content_type,
    ecs_shell_resource_t *resource);

#endif
