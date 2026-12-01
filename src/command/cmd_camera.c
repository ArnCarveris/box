/**
 * @file command/cmd_camera.c
 * @brief The camera command, camera.freeze, which freezes what the views of a camera cull, shed
 * detail and render shadows for, and camera.cascades, which shows their shadow cascades.
 */

#include "command.h"

typedef void (*box_cmd_camera_set_t)(
    ecs_world_t *world,
    ecs_entity_t view,
    bool enabled);

typedef bool (*box_cmd_camera_get_t)(
    const ecs_world_t *world,
    ecs_entity_t view);

/** Freeze or thaw a view.
 *
 * @param world The world
 * @param view The view
 * @param enabled Whether the view freezes
 */
static void box_cmd_camera_freeze_set(
    ecs_world_t *world,
    ecs_entity_t view,
    bool enabled)
{
    if (enabled) {
        ecs_add(world, view, ViewFreeze);
    } else {
        ecs_remove(world, view, ViewFreeze);
    }
}

/** Check whether a view is frozen.
 *
 * @param world The world
 * @param view The view
 * @return Whether it is frozen
 */
static bool box_cmd_camera_freeze_get(
    const ecs_world_t *world,
    ecs_entity_t view)
{
    return ecs_has(world, view, ViewFreeze);
}

/** Show or hide the shadow cascades of a view.
 *
 * @param world The world
 * @param view The view
 * @param enabled Whether the view shows its cascades
 */
static void box_cmd_camera_cascades_set(
    ecs_world_t *world,
    ecs_entity_t view,
    bool enabled)
{
    ecs_get_mut(world, view, View)->debug.cascades = enabled;
    ecs_modified(world, view, View);
}

/** Check whether a view shows its shadow cascades.
 *
 * @param world The world
 * @param view The view
 * @return Whether it shows them
 */
static bool box_cmd_camera_cascades_get(
    const ecs_world_t *world,
    ecs_entity_t view)
{
    return ecs_get(world, view, View)->debug.cascades;
}

/** Set a state of every view of a camera.
 *
 * @param world The world
 * @param camera The camera
 * @param set Sets the state of a view
 * @param enabled The state
 */
static void box_cmd_camera_views(
    ecs_world_t *world,
    ecs_entity_t camera,
    box_cmd_camera_set_t set,
    bool enabled)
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
        set(world, *ecs_vec_get_t(&found, ecs_entity_t, i), enabled);
    }

    ecs_vec_fini_t(NULL, &found, ecs_entity_t);
}

/** Toggle a state of the views of a camera, or set it with on or off, and return the state.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The state and the camera, omitted to toggle the active camera
 * @param get Gets the state of a view
 * @param set Sets the state of a view
 * @param result Receives the state
 */
static void box_cmd_camera_switch(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    box_cmd_camera_get_t get,
    box_cmd_camera_set_t set,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    const char *state = argc > 0 ? *(const char**)argv[0].ptr : NULL;
    ecs_entity_t camera = box_cmd_render_camera(world, argc - 1, &argv[1]), view;
    bool enabled;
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
        enabled = !get(world, view);
    } else if (!ecs_os_strcmp(state, "on")) {
        enabled = true;
    } else if (!ecs_os_strcmp(state, "off")) {
        enabled = false;
    } else {
        ecs_err("invalid state '%s', expected on or off", state);
        goto done;
    }

    box_cmd_camera_views(world, camera, set, enabled);
    *(bool*)result->ptr = enabled;
done:
    return;
}

/** The camera.freeze command: toggle the freeze of the views of a camera.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The state and the camera
 * @param result Receives whether the views are frozen
 */
static void box_cmd_camera_freeze(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    box_cmd_camera_switch(ctx, argc, argv, box_cmd_camera_freeze_get,
        box_cmd_camera_freeze_set, result);
}

/** The camera.cascades command: toggle the shadow cascades of the views of a camera.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The state and the camera
 * @param result Receives whether the views show their cascades
 */
static void box_cmd_camera_cascades(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    box_cmd_camera_switch(ctx, argc, argv, box_cmd_camera_cascades_get,
        box_cmd_camera_cascades_set, result);
}

/** The camera command: print the active camera and the state of its view.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the text
 */
static void box_cmd_camera_status(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t camera = box_cmd_render_camera(world, 0, NULL), view;
    char *path;
    (void)argc;
    (void)argv;
    if (!camera) {
        goto done;
    }

    view = box_cmd_render_view(world, camera, 0, false);
    path = ecs_get_path(world, camera);
    *(char**)result->ptr = flecs_asprintf("%s, freeze %s, cascades %s", path,
        box_cmd_camera_freeze_get(world, view) ? "on" : "off",
        box_cmd_camera_cascades_get(world, view) ? "on" : "off");
    ecs_os_free(path);
done:
    return;
}

/** Register a command that switches a state of the views of a camera.
 *
 * @param world The world
 * @param parent The camera command
 * @param name Name of the command
 * @param brief Description of the command
 * @param camera Description of the camera parameter
 * @param callback The command
 */
static void box_cmd_camera_sub(
    ecs_world_t *world,
    ecs_entity_t parent,
    const char *name,
    const char *brief,
    const char *camera,
    ecs_function_callback_t callback)
{
    box_command_register(world, brief, (ecs_function_desc_t){
        .name = name,
        .parent = parent,
        .return_type = ecs_id(ecs_bool_t),
        .params = {
            { .name = "state", .type = ecs_id(ecs_string_t), .optional = true,
              .brief = "on or off (default: toggle)" },
            { .name = "camera", .type = ecs_id(ecs_entity_t), .optional = true,
              .brief = camera }
        },
        .callback = callback
    });
}

void box_cmd_camera_init(
    ecs_world_t *world)
{
    ecs_entity_t camera = box_command_register(world,
        "Print the active camera; the camera.* commands change how its views draw",
        (ecs_function_desc_t){
            .name = "camera",
            .return_type = ecs_id(ecs_string_t),
            .callback = box_cmd_camera_status
        });

    box_cmd_camera_sub(world, camera, "freeze",
        "Freeze culling, levels of detail and shadows while the camera moves, toggle without a "
        "state",
        "Camera whose views freeze (default: the active camera)", box_cmd_camera_freeze);
    box_cmd_camera_sub(world, camera, "cascades",
        "Show the boxes of the shadow cascades and tint what each of them shadows, toggle "
        "without a state",
        "Camera whose views show their cascades (default: the active camera)",
        box_cmd_camera_cascades);
}
