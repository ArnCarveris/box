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

/** Most bar a bars= option may name */
#define BOX_CMD_BARS_MAX (100000)

/** Get a string argument of a command.
 *
 * @param argc Number of arguments
 * @param argv The arguments
 * @param index Index of the argument
 * @return The argument, an empty string when it is missing
 */
const char* box_cmd_arg_str(
    int32_t argc,
    const ecs_value_t *argv,
    int32_t index);

/** Get an i32 argument of a command.
 *
 * @param argc Number of arguments
 * @param argv The arguments
 * @param index Index of the argument
 * @param fallback Value when the argument is missing
 * @return The argument
 */
int32_t box_cmd_arg_i32(
    int32_t argc,
    const ecs_value_t *argv,
    int32_t index,
    int32_t fallback);

/** Get an f32 argument of a command.
 *
 * @param argc Number of arguments
 * @param argv The arguments
 * @param index Index of the argument
 * @param fallback Value when the argument is missing
 * @return The argument
 */
float box_cmd_arg_f32(
    int32_t argc,
    const ecs_value_t *argv,
    int32_t index,
    float fallback);

/** Get an f64 argument of a command.
 *
 * @param argc Number of arguments
 * @param argv The arguments
 * @param index Index of the argument
 * @param fallback Value when the argument is missing
 * @return The argument
 */
double box_cmd_arg_f64(
    int32_t argc,
    const ecs_value_t *argv,
    int32_t index,
    double fallback);

/** Get a bool argument of a command.
 *
 * @param argc Number of arguments
 * @param argv The arguments
 * @param index Index of the argument
 * @param fallback Value when the argument is missing
 * @return The argument
 */
bool box_cmd_arg_bool(
    int32_t argc,
    const ecs_value_t *argv,
    int32_t index,
    bool fallback);

/** Get an entity argument of a command.
 *
 * @param argc Number of arguments
 * @param argv The arguments
 * @param index Index of the argument
 * @param fallback Value when the argument is missing
 * @return The argument
 */
ecs_entity_t box_cmd_arg_entity(
    int32_t argc,
    const ecs_value_t *argv,
    int32_t index,
    ecs_entity_t fallback);

/** Collect the string arguments of a command from an index on, as the options that
 * box_cmd_options_register added.
 *
 * @param argc Number of arguments
 * @param argv The arguments
 * @param first Index of the first argument
 * @param max Most arguments to collect
 * @param out Receives the arguments, room for max
 * @return Number of arguments collected
 */
int32_t box_cmd_arg_list(
    int32_t argc,
    const ecs_value_t *argv,
    int32_t first,
    int32_t max,
    const char **out);

/** Add the optional string parameters named options of a command that takes a list of options.
 *
 * @param desc The command
 * @param first Index of the first option parameter
 * @param count Number of option parameters
 * @param brief Description of the options
 */
void box_cmd_options_register(
    ecs_function_desc_t *desc,
    int32_t first,
    int32_t count,
    const char *brief);

/** What box_cmd_option_number found in an argument */
typedef enum box_cmd_option_t {
    BoxCmdOptionMatched,        /**< The argument is the option, the number is valid */
    BoxCmdOptionOther,          /**< The argument is not the option */
    BoxCmdOptionInvalid         /**< The argument is the option, the number is not valid */
} box_cmd_option_t;

/** Parse an option key=number with a number from min to max.
 *
 * @param arg The argument
 * @param key The key
 * @param min Smallest value
 * @param max Largest value, HUGE_VAL for no limit
 * @param out Receives the number of a valid option
 * @return Whether the argument is the option, BoxCmdOptionInvalid with an error logged
 */
box_cmd_option_t box_cmd_option_number(
    const char *arg,
    const char *key,
    double min,
    double max,
    double *out);

/** Parse an option key=integer with an integer from min to max.
 *
 * @param arg The argument
 * @param key The key
 * @param min Smallest value
 * @param max Largest value
 * @param out Receives the integer of a valid option
 * @return Whether the argument is the option, BoxCmdOptionInvalid with an error logged
 */
box_cmd_option_t box_cmd_option_int(
    const char *arg,
    const char *key,
    int32_t min,
    int32_t max,
    int32_t *out);

/** Parse the bars of a bars= option: a, or a..b, with 1 <= a <= b <= BOX_CMD_BARS_MAX.
 *
 * @param text The bars, after bars=
 * @param first Receives a
 * @param last Receives b, a when only a is given
 * @return Zero on success, nonzero with an error logged
 */
int box_cmd_option_bars(
    const char *text,
    int32_t *first,
    int32_t *last);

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

/** Register an async command as a script function in box.command.commands.
 *
 * @param world The world
 * @param brief One line description, stored as the doc brief that help lists
 * @param desc The function, its parent box.command.commands when it has none
 * @return The function entity
 */
ecs_entity_t box_command_register_async(
    ecs_world_t *world,
    const char *brief,
    ecs_async_function_desc_t desc);

/** Get the scope of the session that runs the current command.
 *
 * @param world The world
 * @return The scope, 0 for the root or outside of a command
 */
ecs_entity_t box_command_scope(
    const ecs_world_t *world);

/** Register the script_load, script_unload and run commands and the system that unloads.
 *
 * @param world The world
 */
void box_command_scripts_init(
    ecs_world_t *world);

/** Register the logs command, which lists the messages the log tap of box.app keeps.
 *
 * @param world The world
 */
void box_logs_init(
    ecs_world_t *world);

/** Check of a wait: whether the condition an async command waits for holds.
 *
 * @param world The world
 * @param ctx The context of the wait
 * @param frames Frames that ran since the wait started
 * @param result Receives the value the command resolves with, of its return type
 * @return Whether the condition holds, which ends the wait
 */
typedef bool (*box_command_wait_check_t)(
    ecs_world_t *world,
    void *ctx,
    int32_t frames,
    ecs_value_t *result);

/** What an async command waits for and how long */
typedef struct box_command_wait_desc_t {
    box_command_wait_check_t check; /**< Whether the condition holds */
    ecs_entity_t type;              /**< Return type of the command, the type of the result */
    void *ctx;                      /**< Context passed to check */
    ecs_ctx_free_t ctx_free;        /**< Frees ctx when the wait ends, NULL to keep it */
    double seconds;                 /**< Seconds the wait lasts at most, 0 for no limit */
    int32_t frames;                 /**< Frames the wait lasts at least before seconds end it */
} box_command_wait_desc_t;

/** Wait for a condition in the callback of an async command. The condition is checked now and
 * after every frame; the future resolves with the result of the check that held, or of the last
 * check once the wait spent both its seconds and its frames.
 *
 * @param world The world
 * @param future The future of the command, released by the wait
 * @param desc The condition and the limits of the wait
 */
void box_command_wait(
    ecs_world_t *world,
    ecs_script_future_t *future,
    const box_command_wait_desc_t *desc);

/** Cancel callback of the async commands that wait with box_command_wait: end the wait of a
 * cancelled future.
 *
 * @param ctx The call context
 * @param future The cancelled future
 */
void box_command_wait_cancel(
    const ecs_function_ctx_t *ctx,
    ecs_script_future_t *future);

/** Register the system that checks the waits of async commands, and the frame_wait and
 * edit.wait_loaded commands.
 *
 * @param world The world
 */
void box_command_waits_init(
    ecs_world_t *world);

/** Folder of the files of resources in the file system of the page */
#define BOX_COMMAND_WEB_DIR "/tmp"

/** Create a resource in the session of the command that runs, in the resource folder of the
 * process, and get its file. In the browser, which has no sessions, the file is a new file
 * stem_n in BOX_COMMAND_WEB_DIR with the extension of the content type.
 *
 * @param world The world
 * @param content_type The content type, such as "audio/wav"
 * @param stem Start of the name of the file in the browser
 * @param resource Receives the resource, unused in the browser
 * @return The file, which the caller frees; NULL with an error logged outside of a session
 */
char* box_command_resource(
    ecs_world_t *world,
    const char *content_type,
    const char *stem,
    ecs_shell_resource_t *resource);

/** Get the text a command that wrote a resource returns: the name of the resource, the file in
 * the browser.
 *
 * @param path The file of the resource
 * @param resource The resource
 * @return The text, which the caller frees
 */
char* box_command_resource_result(
    const char *path,
    const ecs_shell_resource_t *resource);

/** Style of a part of formatted command output, which the console picks a color by */
typedef enum box_command_style_t {
    BoxStyleText,       /**< The message of an error */
    BoxStyleError,      /**< The error: label of an error */
    BoxStyleDim,        /**< Parent part of a path, tree guides, line numbers, error details */
    BoxStyleEntity,     /**< Entity name */
    BoxStyleComponent,  /**< Component or id */
    BoxStyleKey,        /**< Member name of a value, label of a field */
    BoxStyleNumber,     /**< Number */
    BoxStyleString,     /**< String */
    BoxStyleBoolean,    /**< true or false */
    BoxStyleKeyword,    /**< null, keyword of flecs script */
    BoxStyleCommand,    /**< Command name in help */
    BoxStyleParam,      /**< Parameter in help */
    BoxStyleType,       /**< Type of a parameter in help */
    BoxStyleBrief,      /**< Description in help */
    BoxStyleMatch,      /**< Text a grep matched */
    BoxStyleAdded,      /**< Added line of a diff */
    BoxStyleRemoved,    /**< Removed line of a diff */
    BoxStyleRed,        /**< ANSI red */
    BoxStyleGreen,      /**< ANSI green */
    BoxStyleYellow,     /**< ANSI yellow */
    BoxStyleBlue,       /**< ANSI blue */
    BoxStyleMagenta,    /**< ANSI magenta */
    BoxStyleCyan,       /**< ANSI cyan */
    BoxStyleWhite,      /**< ANSI white */
    BoxStyleGrey,       /**< ANSI grey */
    BoxStyleNone        /**< No style of its own, never stored in a span */
} box_command_style_t;

/** A styled byte range of formatted command output */
typedef struct box_command_span_t {
    int32_t start;              /**< First byte */
    int32_t end;                /**< Byte after the range */
    box_command_style_t style;  /**< The style */
} box_command_span_t;

/** State of formatting the results of commands as text.
 *
 * The results of the shell are laid out for reading, like the terminal widgets of the flecs
 * explorer, and ANSI codes in strings become styles. Without spans the text is the same, without
 * styles. */
typedef struct box_command_fmt_t {
    const ecs_world_t *world;   /**< The world */
    const BoxCommandTypes *types; /**< The result types of the shell, NULL for none */
    ecs_strbuf_t buf;           /**< Receives the text */
    ecs_vec_t *spans;           /**< Receives the box_command_span_t of the text, later ones over
                                 *   earlier ones, NULL for plain text */
    ecs_entity_t scope;         /**< Paths are shown relative to it, 0 for full paths */
    const char *command;        /**< Name of the command, NULL for none */
    const char *pattern;        /**< First argument of the command, the text a grep looks for */
    int32_t number_width;       /**< Digits of the widest line number of script lines */
    bool comment;               /**< Whether the next script line starts inside a block comment */
} box_command_fmt_t;

/** Called before the result of a command is formatted, to set what the result is shown for.
 *
 * @param fmt The formatting state, whose scope, command and pattern it may set
 * @param index Index of the result
 * @param ctx Context passed to box_command_fmt_shell
 */
typedef void (*box_command_fmt_each_t)(
    box_command_fmt_t *fmt,
    int32_t index,
    void *ctx);

/** Append a command result by its type.
 *
 * @param fmt The formatting state
 * @param type The type
 * @param ptr The value
 */
void box_command_fmt_value(
    box_command_fmt_t *fmt,
    ecs_entity_t type,
    const void *ptr);

/** Append text in which ANSI color codes (ESC[0;31m, or [[0;31m) become styles. Plain text
 * keeps the codes.
 *
 * @param fmt The formatting state
 * @param base Style of the text outside of a color code, BoxStyleNone for none of its own
 * @param text The text
 * @param len Bytes of the text, -1 for all of it
 */
void box_command_fmt_ansi(
    box_command_fmt_t *fmt,
    box_command_style_t base,
    const char *text,
    int32_t len);

/** Append an error: the BOX_COMMAND_ERROR label, the first line and the further lines dimmed.
 *
 * @param fmt The formatting state
 * @param msg The error, with or without the label
 */
void box_command_fmt_error(
    box_command_fmt_t *fmt,
    const char *msg);

/** Append the output of a command line: every result on its own line, or only the errors, one
 * per line, when the commands logged errors, as a command that logs an error still returns a
 * value.
 *
 * @param fmt The formatting state
 * @param r The result of the line
 * @param each Called before each result, NULL for none
 * @param ctx Context passed to each
 * @return Whether the commands logged errors
 */
bool box_command_fmt_shell(
    box_command_fmt_t *fmt,
    const ecs_shell_result_t *r,
    box_command_fmt_each_t each,
    void *ctx);

/** What a lexeme of a value, JSON or flecs script is */
typedef enum box_command_lexeme_t {
    BoxLexString,               /**< String in double quotes or backticks */
    BoxLexNumber,               /**< Number with its sign, fraction, exponent and suffix */
    BoxLexWord,                 /**< Word: a name, keyword or path */
    BoxLexComment,              /**< Line or block comment */
    BoxLexOther                 /**< Any other byte */
} box_command_lexeme_t;

/** A lexeme of a value, JSON or flecs script */
typedef struct box_command_lex_t {
    box_command_lexeme_t kind;  /**< What the lexeme is */
    int32_t start;              /**< First byte */
    int32_t end;                /**< Byte after the lexeme */
} box_command_lex_t;

/** Test whether a byte is white space.
 *
 * @param c The byte
 * @return Whether it is a space, tab, newline, carriage return, vertical tab or form feed
 */
bool box_command_is_space(
    char c);

/** Test whether a byte is a digit.
 *
 * @param c The byte
 * @return Whether it is 0 to 9
 */
bool box_command_is_digit(
    char c);

/** Test whether a byte starts a word.
 *
 * @param c The byte
 * @return Whether it is a letter, an underscore or part of a multibyte character
 */
bool box_command_is_alpha(
    char c);

/** Test whether a byte continues a word.
 *
 * @param c The byte
 * @return Whether it starts a word or is a digit or a dot
 */
bool box_command_is_word(
    char c);

/** Skip a string in double quotes or backticks, a string that is not closed runs to the end.
 *
 * @param text The text
 * @param at The opening quote
 * @param len Bytes of the text
 * @return The byte after the closing quote
 */
int32_t box_command_lex_string(
    const char *text,
    int32_t at,
    int32_t len);

/** Find the next lexeme of a value, JSON or flecs script.
 *
 * @param text The text
 * @param at The first byte of the lexeme
 * @param len Bytes of the text
 * @param out Receives the lexeme
 */
void box_command_lex_next(
    const char *text,
    int32_t at,
    int32_t len,
    box_command_lex_t *out);

/** Test whether a lexeme is a word.
 *
 * @param text The text of the lexeme
 * @param lex The lexeme
 * @param word The word
 * @return Whether the lexeme is the word
 */
bool box_command_lex_is(
    const char *text,
    const box_command_lex_t *lex,
    const char *word);

#endif
