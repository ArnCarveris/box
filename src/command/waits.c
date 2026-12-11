/**
 * @file command/waits.c
 * @brief The waits of async commands, and the frame_wait and edit.wait_loaded commands.
 *
 * A command runs on the thread that runs the frames, so a command that waits for frames returns a
 * future. WaitCheck checks each wait after every frame and resolves its future once it is over.
 */

#include "command.h"

/** Path of the function that tells whether the editor loaded its scene */
#define BOX_COMMAND_LOADED BOX_COMMAND_SCOPE ".edit.loaded"

/** An async command that waits for a condition */
typedef struct box_command_wait_t {
    ecs_script_future_t *future;    /**< Future the wait resolves */
    box_command_wait_check_t check; /**< Whether the condition holds */
    ecs_entity_t type;              /**< Type of the result */
    void *ctx;                      /**< Context of check */
    ecs_ctx_free_t ctx_free;        /**< Frees ctx, NULL to keep it */
    ecs_time_t start;               /**< When the wait started */
    double seconds;                 /**< Seconds the wait lasts at most, 0 for no limit */
    int32_t frames;                 /**< Frames the wait lasts at least before seconds end it */
    int32_t ran;                    /**< Frames that ran since the wait started */
} box_command_wait_t;

/** Singleton with the waits of the async commands */
typedef struct BoxCommandWaits {
    ecs_vec_t waits;                /**< box_command_wait_t, in the order they started */
} BoxCommandWaits;

/** The BoxCommandWaits component */
static ECS_COMPONENT_DECLARE(BoxCommandWaits);

/** End a wait: free its context and release its future.
 *
 * @param wait The wait
 */
static void box_command_wait_fini(
    box_command_wait_t *wait)
{
    if (wait->ctx_free) {
        wait->ctx_free(wait->ctx);
    }

    ecs_script_future_release(wait->future);
}

/** End the waits that are left.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info of the component
 */
static void box_command_waits_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    BoxCommandWaits *waits = ptr;
    int32_t i, j;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_command_wait_t *array = ecs_vec_first_t(&waits[i].waits, box_command_wait_t);
        for (j = 0; j < ecs_vec_count(&waits[i].waits); j ++) {
            box_command_wait_fini(&array[j]);
        }

        ecs_vec_fini_t(NULL, &waits[i].waits, box_command_wait_t);
    }
}

/** Whether a wait spent both its seconds and its frames.
 *
 * @param wait The wait
 * @return Whether the wait is over without its condition
 */
static bool box_command_wait_spent(
    const box_command_wait_t *wait)
{
    ecs_time_t start = wait->start;
    bool result = false;
    if (wait->seconds > 0 || wait->frames > 0) {
        result = ecs_time_measure(&start) >= wait->seconds && wait->ran >= wait->frames;
    }

    return result;
}

/** Check the condition of a wait and resolve its future when it holds or the wait is spent.
 *
 * @param world The world
 * @param wait The wait
 * @return Whether the future was resolved, which ends the wait
 */
static bool box_command_wait_poll(
    ecs_world_t *world,
    const box_command_wait_t *wait)
{
    ecs_value_t result = ecs_value_new(world, wait->type);
    bool done = wait->check(world, wait->ctx, wait->ran, &result) ||
        box_command_wait_spent(wait);
    if (done) {
        ecs_script_future_resolve(wait->future, &result);
    }

    ecs_value_fini(world, &result);

    return done;
}

/** Find the wait of a future.
 *
 * @param waits The waits
 * @param future The future
 * @return Index of the wait, -1 when there is none
 */
static int32_t box_command_wait_find(
    const BoxCommandWaits *waits,
    const ecs_script_future_t *future)
{
    const box_command_wait_t *array = ecs_vec_first_t(&waits->waits, box_command_wait_t);
    int32_t i, result = -1;
    for (i = 0; i < ecs_vec_count(&waits->waits) && result < 0; i ++) {
        if (array[i].future == future) {
            result = i;
        }
    }

    return result;
}

/** Remove the wait of a future and end it.
 *
 * @param world The world
 * @param future The future
 */
static void box_command_wait_remove(
    ecs_world_t *world,
    const ecs_script_future_t *future)
{
    BoxCommandWaits *waits = ecs_singleton_get_mut(world, BoxCommandWaits);
    int32_t index = waits ? box_command_wait_find(waits, future) : -1;
    if (index >= 0) {
        box_command_wait_t wait = *ecs_vec_get_t(&waits->waits, box_command_wait_t, index);
        ecs_vec_remove_ordered_t(&waits->waits, box_command_wait_t, index);
        box_command_wait_fini(&wait);
    }
}

void box_command_wait(
    ecs_world_t *world,
    ecs_script_future_t *future,
    const box_command_wait_desc_t *desc)
{
    box_command_wait_t wait = {
        .future = future,
        .check = desc->check,
        .type = desc->type,
        .ctx = desc->ctx,
        .ctx_free = desc->ctx_free,
        .seconds = desc->seconds,
        .frames = desc->frames
    };

    ecs_time_measure(&wait.start);
    if (box_command_wait_poll(world, &wait)) {
        box_command_wait_fini(&wait);
    } else {
        BoxCommandWaits *waits = ecs_singleton_ensure(world, BoxCommandWaits);
        ecs_vec_append_t(NULL, &waits->waits, box_command_wait_t)[0] = wait;
    }
}

void box_command_wait_cancel(
    const ecs_function_ctx_t *ctx,
    ecs_script_future_t *future)
{
    box_command_wait_remove(ctx->world, future);
}

/** Check the waits after a frame, in the order they started, and end the waits that are over.
 * A check may start or cancel waits, so a wait is found again by its future after its check.
 *
 * @param it Iterator of the system, which has no terms
 */
static void BoxCommandWaitCheck(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    const BoxCommandWaits *waits = ecs_singleton_get(world, BoxCommandWaits);
    int32_t i = 0;
    while (waits && i < ecs_vec_count(&waits->waits)) {
        box_command_wait_t *ptr = ecs_vec_get_t(&waits->waits, box_command_wait_t, i);
        ptr->ran ++;
        box_command_wait_t wait = *ptr;
        bool done = box_command_wait_poll(world, &wait);
        waits = ecs_singleton_get(world, BoxCommandWaits);
        int32_t index = waits ? box_command_wait_find(waits, wait.future) : -1;
        if (done && index >= 0) {
            box_command_wait_remove(world, wait.future);
            waits = ecs_singleton_get(world, BoxCommandWaits);
        }

        if (index >= 0) {
            i = done ? index : index + 1;
        }
    }
}

/** Check of frame_wait: whether the frames the command waits for ran.
 *
 * @param world The world
 * @param ctx The number of frames, an int32_t
 * @param frames Frames that ran since the wait started
 * @param result Receives whether the frames ran
 * @return Whether the frames ran
 */
static bool box_cmd_frames_ran(
    ecs_world_t *world,
    void *ctx,
    int32_t frames,
    ecs_value_t *result)
{
    bool ran = frames >= *(int32_t*)ctx;
    (void)world;
    *(bool*)result->ptr = ran;

    return ran;
}

/** The frame_wait command: resolve with true once a number of frames ran.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The number of frames
 * @param future Future of the command
 */
static void box_cmd_frame_wait(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_script_future_t *future)
{
    int32_t *frames = ecs_os_malloc_t(int32_t);
    frames[0] = box_cmd_arg_i32(argc, argv, 0, 1);
    box_command_wait(ctx->world, future, &(box_command_wait_desc_t){
        .check = box_cmd_frames_ran,
        .type = ecs_id(ecs_bool_t),
        .ctx = frames,
        .ctx_free = ecs_os_api.free_
    });
}

/** Check of edit.wait_loaded: whether edit.loaded returns true. Before the editor defines
 * edit.loaded, such as while it opens, the scene is not loaded.
 *
 * @param world The world
 * @param ctx Unused
 * @param frames Unused
 * @param result Receives whether the scene is loaded
 * @return Whether the scene is loaded
 */
static bool box_cmd_scene_loaded(
    ecs_world_t *world,
    void *ctx,
    int32_t frames,
    ecs_value_t *result)
{
    ecs_entity_t fn = ecs_lookup(world, BOX_COMMAND_LOADED);
    const EcsScriptFunction *f = fn ? ecs_get(world, fn, EcsScriptFunction) : NULL;
    bool *loaded = result->ptr;
    (void)ctx;
    (void)frames;
    loaded[0] = false;
    if (f && f->callback && f->return_type == ecs_id(ecs_bool_t) &&
        ecs_function_call(world, fn, 0, NULL, result))
    {
        loaded[0] = false;
    }

    return loaded[0];
}

/** The edit.wait_loaded command: resolve with true once the editor loaded its scene, see
 * edit.loaded, or with false once timeout seconds passed.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The timeout in seconds, none or 0 to wait without a limit
 * @param future Future of the command
 */
static void box_cmd_wait_loaded(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_script_future_t *future)
{
    box_command_wait(ctx->world, future, &(box_command_wait_desc_t){
        .check = box_cmd_scene_loaded,
        .type = ecs_id(ecs_bool_t),
        .seconds = box_cmd_arg_f64(argc, argv, 0, 0)
    });
}

void box_command_waits_init(
    ecs_world_t *world)
{
    ECS_COMPONENT_DEFINE(world, BoxCommandWaits);
    ecs_set_hooks(world, BoxCommandWaits, {
        .ctor = flecs_default_ctor,
        .dtor = box_command_waits_dtor,
        .flags = ECS_TYPE_HOOK_COPY_ILLEGAL | ECS_TYPE_HOOK_MOVE_ILLEGAL
    });
    ecs_singleton_add(world, BoxCommandWaits);

    box_command_register_async(world, "Wait until a number of frames ran, returns true",
        (ecs_async_function_desc_t){
            .name = "frame_wait",
            .params = {
                { .name = "frames", .type = ecs_id(ecs_i32_t), .optional = true,
                  .brief = "Frames to wait for (default: 1)" }
            },
            .return_type = ecs_id(ecs_bool_t),
            .callback = box_cmd_frame_wait,
            .cancel = box_command_wait_cancel
        });

    box_command_register_async(world,
        "Wait until the editor loaded its scene, see edit.loaded; false after timeout seconds",
        (ecs_async_function_desc_t){
            .name = "wait_loaded",
            .parent = ecs_entity(world, {
                .name = "edit", .parent = ecs_lookup(world, BOX_COMMAND_SCOPE) }),
            .params = {
                { .name = "timeout", .type = ecs_id(ecs_f64_t), .optional = true,
                  .brief = "Seconds to wait at most (default: no limit)" }
            },
            .return_type = ecs_id(ecs_bool_t),
            .callback = box_cmd_wait_loaded,
            .cancel = box_command_wait_cancel
        });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "WaitCheck" }),
        .phase = EcsPostFrame,
        .run = BoxCommandWaitCheck,
        .immediate = true
    });
}
