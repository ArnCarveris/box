/**
 * @file box/command.h
 * @brief Box commands for the flecs script shell, as script functions in box.command.commands.
 *
 * box.command registers the logs, script_load, script_unload and run commands; box.input,
 * box.picking, box.surface, box.fps and box.audio import it and add their own. A script adds
 * a command by declaring a function in the module box.command.commands. Sessions, parsing and builtins (ls, get,
 * set, query, ...) are the flecs shell's; box commands are searched first and override them.
 *
 * Sessions are opened with ecs_shell_session_init and run with ecs_shell_run, or remotely
 * with the shell endpoints of the flecs REST API (PUT /shell/session).
 */

#ifndef BOX_COMMAND_H
#define BOX_COMMAND_H

#include <flecs.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Prefix of an error line in the output of box_command_run */
#define BOX_COMMAND_ERROR "error: "

/** Path of the scope that holds the box commands */
#define BOX_COMMAND_SCOPE "box.command.commands"

/** Width of the lines the script edit commands write values on, as the editor saves them */
#define BOX_COMMAND_EDIT_WIDTH (100)

/** Most steps of a cursor walk (mouse_sweep, mouse_drag, action_drag) */
#define BOX_COMMAND_STEPS_MAX (1000)

/** Most frames a command argument such as dur may span */
#define BOX_COMMAND_FRAMES_MAX (36000)

/** The result types of the flecs shell commands that box lays out itself */
typedef enum box_command_type_t {
    BoxCommandInfo,             /**< help */
    BoxCommandTreeNode,         /**< tree */
    BoxCommandComponentValue,   /**< Component and value */
    BoxCommandEntityInfo,       /**< inspect, cat */
    BoxCommandDocInfo,          /**< doc, man */
    BoxCommandQueryRow,         /**< query */
    BoxCommandGrepMatch,        /**< grep */
    BoxCommandScriptInfo,       /**< scripts */
    BoxCommandScriptLine,       /**< script_read, script_replace, script_patch, script_set */
    BoxCommandScriptMatch,      /**< script_grep */
    BoxCommandScriptLocation,   /**< script_where */
    BoxCommandScriptError,      /**< script_errors */
    BoxCommandTypeCount         /**< Number of types */
} box_command_type_t;

/** Singleton with the entities of the result types of the flecs shell, found once when
 * box.command is imported */
typedef struct BoxCommandTypes {
    ecs_entity_t types[BoxCommandTypeCount]; /**< The types, 0 for a type that is not there */
} BoxCommandTypes;

/** The BoxCommandTypes component */
extern ECS_COMPONENT_DECLARE(BoxCommandTypes);

/** Find which result type of the flecs shell a type is.
 *
 * @param types The result types, NULL for none
 * @param type The type
 * @return The result type, BoxCommandTypeCount for another type
 */
box_command_type_t box_command_type(
    const BoxCommandTypes *types,
    ecs_entity_t type);

/** Test whether a parameter of a command repeats the one before it, an optional one with the
 * same name. Help lists such a parameter once, as [name...].
 *
 * @param params The parameters
 * @param i The index of the parameter
 * @return Whether it repeats
 */
bool box_command_param_repeats(
    const ecs_shell_param_info_t *params,
    int32_t i);

/** Register the box.command module.
 *
 * Imports the flecs script shell and adds box.command.commands to the front of
 * EcsScriptShell.command_paths.
 *
 * @param world The world
 */
void BoxCommandImport(
    ecs_world_t *world);

/** Run a command line in a shell session and format its result as text.
 *
 * The result of each command is formatted with box_command_format, one per line. When the
 * commands logged errors the output is only the errors, one per line that starts with
 * BOX_COMMAND_ERROR, as a command that logs an error still returns a value.
 *
 * @param world The world
 * @param session The session, created with ecs_shell_session_init
 * @param line The command line
 * @param error Set to whether the command logged an error, NULL to ignore
 * @return The output, which the caller frees
 */
char* box_command_run(
    ecs_world_t *world,
    ecs_entity_t session,
    const char *line,
    bool *error);

/** Get the value of the last command that ran in a shell result.
 *
 * A command line can contain multiple commands, ecs_shell_run returns one value per command.
 * The value of the line is the value of its last command.
 *
 * @param r The result of ecs_shell_run
 * @return The value, NULL when no command ran
 */
const ecs_value_t* box_command_value(
    const ecs_shell_result_t *r);

/** Get the file of a resource that a command created in a session.
 *
 * The flecs shell keeps the resources of a session in .flecs/shell/<session> under the working
 * directory.
 *
 * @param world The world
 * @param session The session
 * @param name The name of the resource, as ecs_shell_resource_t.name
 * @return The path of the file, which the caller frees, NULL when the session has no resources
 */
char* box_command_resource_file(
    const ecs_world_t *world,
    ecs_entity_t session,
    const char *name);

/** Format a command result as text.
 *
 * The value is laid out as the console shows it, without colors: a string as is without its
 * ANSI codes, an entity as its path, the result types of the shell (help, tree, inspect, query,
 * grep, the script commands) laid out for reading, the elements of a vector or array one per
 * line in the same way, and any other value as JSON.
 *
 * @param world The world
 * @param value The value, an empty value formats as an empty string
 * @return The text, which the caller frees
 */
char* box_command_format(
    const ecs_world_t *world,
    const ecs_value_t *value);

/** Load the scripts of etc/commands, found in the working directory or an ancestor, as managed
 * scripts. A function such a script declares in the module box.command.commands is a command.
 * BoxImport calls it once every module of box is imported.
 *
 * @param world The world
 */
void box_command_scripts_load(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#endif
