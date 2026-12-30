/**
 * @file controllers/commands.c
 * @brief The fly command: free flight of the first person controllers.
 */

#include "controllers.h"
#include "../command/command.h"

/** Set or toggle the free flight of every first person controller. One in a seat stays there.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments: the state
 * @param result Receives whether a controller flies now
 */
static void box_cmd_fly(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    box_cmd_switch_t state = box_cmd_switch_arg(argc, argv, 0);
    bool flies = false;
    int32_t i;
    ecs_iter_t it = ecs_each(world, FirstPersonController);
    while (ecs_each_next(&it)) {
        FirstPersonController *fp = ecs_field(&it, FirstPersonController, 0);
        for (i = 0; i < it.count; i ++) {
            if (!fp[i].seat) {
                fp[i].flying = box_cmd_switch_apply(state, fp[i].flying);
                fp[i].velocity[1] = 0;
                flies = flies || fp[i].flying;
            }
        }
    }

    *(bool*)result->ptr = flies;
}

void box_controller_commands_init(
    ecs_world_t *world)
{
    box_command_register(world,
        "Set or toggle free flight: Forward and Back then move along the view",
        (ecs_function_desc_t){
            .name = "fly",
            .return_type = ecs_id(ecs_bool_t),
            .params = {
                { .name = "state", .type = ecs_id(box_cmd_switch_t), .optional = true,
                  .brief = "on, off or toggle (default: toggle)" }
            },
            .callback = box_cmd_fly
        });
}
