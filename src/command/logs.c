/**
 * @file command/logs.c
 * @brief The logs command: lists the log messages the log tap of box.app keeps.
 */

#include "command.h"

/** Messages the logs command lists when no count is given */
#define BOX_LOGS_DEFAULT (20)

/** The logs command: list the last count messages at a level or more severe.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The level and the count
 * @param result Receives the output
 */
static void box_log_command(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const char *name = argc > 0 ? *(char**)argv[0].ptr : NULL;
    int32_t count = argc > 1 ? *(ecs_i32_t*)argv[1].ptr : 0;
    int32_t level;
    if (box_app_log_level(name, &level)) {
        ecs_err("unknown log level '%s'", name);
        goto done;
    }

    ecs_function_read(ctx, ecs_id(AppLog), ecs_id(AppLog));
    *(char**)result->ptr = box_app_log_list(level, count > 0 ? count : BOX_LOGS_DEFAULT);
done:
    return;
}

void box_logs_init(
    ecs_world_t *world)
{
    box_command_register(world, "Show the last count log messages at level or more severe",
        (ecs_function_desc_t){
            .name = "logs",
            .return_type = ecs_id(ecs_string_t),
            .params = {
                { .name = "level", .type = ecs_id(ecs_string_t), .optional = true,
                  .brief = "fatal, error, warning, info, debug or a number (default: all)" },
                { .name = "count", .type = ecs_id(ecs_i32_t), .optional = true,
                  .brief = "Messages to show (default: 20)" }
            },
            .callback = box_log_command,
            .reactive = true
        });
}
