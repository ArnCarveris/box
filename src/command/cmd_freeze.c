/**
 * @file command/cmd_freeze.c
 * @brief The freeze command: freeze what the views of a camera cull, shed detail and render
 * shadows for, while the camera moves on.
 */

#include "command.h"

/** Freeze or thaw every view of a camera.
 *
 * @param world The world
 * @param camera The camera
 * @param freeze Whether the views freeze
 */
static void box_cmd_freeze_views(
    ecs_world_t *world,
    ecs_entity_t camera,
    bool freeze)
{
    ecs_vec_t found;
    int32_t i;
    ecs_vec_init_t(NULL, &found, ecs_entity_t, 0);
    ecs_iter_t it = ecs_each(world, View);
    while (ecs_each_next(&it)) {
        const View *views = ecs_field(&it, View, 0);
        for (i = 0; i < it.count; i ++) {
            if (views[i].camera == camera) {
                *ecs_vec_append_t(NULL, &found, ecs_entity_t) = it.entities[i];
            }
        }
    }

    for (i = 0; i < ecs_vec_count(&found); i ++) {
        ecs_entity_t view = *ecs_vec_get_t(&found, ecs_entity_t, i);
        if (freeze) {
            ecs_add(world, view, ViewFreeze);
        } else {
            ecs_remove(world, view, ViewFreeze);
        }
    }

    ecs_vec_fini_t(NULL, &found, ecs_entity_t);
}

/** The freeze command: toggle the freeze of the views of a camera, or set it with on or off, and
 * return the state.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The state and the camera, omitted to toggle the active camera
 * @param result Receives whether the views are frozen
 */
static void box_cmd_freeze(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    const char *state = argc > 0 ? *(const char**)argv[0].ptr : NULL;
    ecs_entity_t camera = box_cmd_render_camera(world, argc - 1, &argv[1]), view;
    bool freeze;
    if (!camera) {
        goto done;
    }

    view = box_cmd_render_view(world, camera, 0, false);
    if (!view) {
        char *path = ecs_get_path(world, camera);
        ecs_err("no view renders camera '%s'", path);
        ecs_os_free(path);
        goto done;
    }

    if (!state || !state[0] || !ecs_os_strcmp(state, "-")) {
        freeze = !ecs_has(world, view, ViewFreeze);
    } else if (!ecs_os_strcmp(state, "on")) {
        freeze = true;
    } else if (!ecs_os_strcmp(state, "off")) {
        freeze = false;
    } else {
        ecs_err("invalid state '%s', expected on or off", state);
        goto done;
    }

    box_cmd_freeze_views(world, camera, freeze);
    *(bool*)result->ptr = freeze;
done:
    return;
}

void box_cmd_freeze_init(
    ecs_world_t *world)
{
    box_command_register(world,
        "Freeze culling, levels of detail and shadows while the camera moves, toggle without a "
        "state",
        (ecs_function_desc_t){
            .name = "freeze",
            .return_type = ecs_id(ecs_bool_t),
            .params = {
                { .name = "state", .type = ecs_id(ecs_string_t), .optional = true,
                  .brief = "on or off (default: toggle)" },
                { .name = "camera", .type = ecs_id(ecs_entity_t), .optional = true,
                  .brief = "Camera whose views freeze (default: the active camera)" }
            },
            .callback = box_cmd_freeze
        });
}
