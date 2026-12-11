/**
 * @file Wait.c
 * @brief Tests for the async commands that wait for frames: frame_wait, edit.wait_loaded and
 * input_wait with a timeout.
 */

#include <box.h>
#include <bake_test.h>
#include <string.h>

static bool wait_scene_loaded = false;

static void Wait_loaded(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    *(bool*)result->ptr = wait_scene_loaded;
}

void Wait_frame_wait(void) {
    // command/waits
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_shell_task_t *task = ecs_shell_task_new(world, s, "frame_wait 3");
    test_int(ecs_shell_task_resume(task), EcsScriptTaskPending);

    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_shell_task_resume(task), EcsScriptTaskPending);

    ecs_progress(world, 0);
    test_int(ecs_shell_task_resume(task), EcsScriptTaskDone);

    const ecs_shell_result_t *r = ecs_shell_task_result(task);
    test_int(ecs_vec_count(&r->errors), 0);
    test_int(ecs_vec_count(&r->results), 1);
    const ecs_value_t *v = ecs_vec_first_t(&r->results, ecs_value_t);
    test_uint(v->type, ecs_id(ecs_bool_t));
    test_bool(*(bool*)v->ptr, true);
    ecs_shell_task_free(task);

    ecs_fini(world);
}

void Wait_frame_wait_cancel(void) {
    // command/waits
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_shell_task_t *task = ecs_shell_task_new(world, s, "frame_wait 2; frame_wait 1");
    test_int(ecs_shell_task_resume(task), EcsScriptTaskPending);
    ecs_shell_task_cancel(task, "stopped");
    test_int(ecs_shell_task_resume(task), EcsScriptTaskCancelled);

    const ecs_shell_result_t *r = ecs_shell_task_result(task);
    test_int(ecs_vec_count(&r->errors), 1);
    test_str(ecs_vec_first_t(&r->errors, char*)[0],
        "command 'frame_wait' was cancelled: stopped");
    ecs_shell_task_free(task);

    ecs_progress(world, 0);
    ecs_progress(world, 0);

    ecs_fini(world);
}

void Wait_frame_wait_in_line(void) {
    // command/waits
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out = box_command_run(world, s, "frame_wait 0", &error);
    test_bool(error, false);
    test_str(out, "true");
    ecs_os_free(out);

    out = box_command_run(world, s, "frame_wait 1", &error);
    test_bool(error, true);
    test_assert(strstr(out, "command 'frame_wait' was cancelled") != NULL);
    ecs_os_free(out);

    ecs_progress(world, 0);

    ecs_fini(world);
}

void Wait_wait_loaded(void) {
    // command/waits
    wait_scene_loaded = false;

    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_function(world, {
        .name = "loaded",
        .parent = ecs_lookup(world, BOX_COMMAND_SCOPE ".edit"),
        .return_type = ecs_id(ecs_bool_t),
        .callback = Wait_loaded
    });

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_shell_task_t *task = ecs_shell_task_new(world, s, "edit.wait_loaded");
    test_int(ecs_shell_task_resume(task), EcsScriptTaskPending);

    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_shell_task_resume(task), EcsScriptTaskPending);

    wait_scene_loaded = true;
    test_int(ecs_shell_task_resume(task), EcsScriptTaskPending);
    ecs_progress(world, 0);
    test_int(ecs_shell_task_resume(task), EcsScriptTaskDone);

    const ecs_shell_result_t *r = ecs_shell_task_result(task);
    test_int(ecs_vec_count(&r->errors), 0);
    const ecs_value_t *v = ecs_vec_first_t(&r->results, ecs_value_t);
    test_uint(v->type, ecs_id(ecs_bool_t));
    test_bool(*(bool*)v->ptr, true);
    ecs_shell_task_free(task);

    bool error = true;
    char *out = box_command_run(world, s, "edit.wait_loaded", &error);
    test_bool(error, false);
    test_str(out, "true");
    ecs_os_free(out);

    ecs_fini(world);
}

void Wait_wait_loaded_timeout(void) {
    // command/waits
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_shell_task_t *task = ecs_shell_task_new(world, s, "edit.wait_loaded 0.01");
    test_int(ecs_shell_task_resume(task), EcsScriptTaskPending);

    int32_t i;
    for (i = 0; i < 1000 && ecs_shell_task_resume(task) == EcsScriptTaskPending; i ++) {
        ecs_os_sleep(0, 1000 * 1000);
        ecs_progress(world, 0);
    }

    test_int(ecs_shell_task_resume(task), EcsScriptTaskDone);
    const ecs_shell_result_t *r = ecs_shell_task_result(task);
    test_int(ecs_vec_count(&r->errors), 0);
    const ecs_value_t *v = ecs_vec_first_t(&r->results, ecs_value_t);
    test_uint(v->type, ecs_id(ecs_bool_t));
    test_bool(*(bool*)v->ptr, false);
    ecs_shell_task_free(task);

    ecs_fini(world);
}

void Wait_input_wait_drained(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "key_press W 3", NULL));

    ecs_shell_task_t *task = ecs_shell_task_new(world, s, "input_wait 30");
    test_int(ecs_shell_task_resume(task), EcsScriptTaskPending);

    int32_t i;
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
        test_int(ecs_shell_task_resume(task), EcsScriptTaskPending);
    }

    ecs_progress(world, 0);
    test_int(ecs_shell_task_resume(task), EcsScriptTaskDone);

    const ecs_shell_result_t *r = ecs_shell_task_result(task);
    const ecs_value_t *v = ecs_vec_first_t(&r->results, ecs_value_t);
    test_uint(v->type, ecs_id(ecs_i32_t));
    test_int(*(int32_t*)v->ptr, 0);
    ecs_shell_task_free(task);
    test_bool(ecs_singleton_get(world, Input)->keys[KeyW].released, true);

    ecs_fini(world);
}

void Wait_input_wait_spent(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "key_press W 10", NULL));

    ecs_shell_task_t *task = ecs_shell_task_new(world, s, "input_wait 0 2");
    test_int(ecs_shell_task_resume(task), EcsScriptTaskPending);

    ecs_progress(world, 0);
    test_int(ecs_shell_task_resume(task), EcsScriptTaskPending);
    ecs_progress(world, 0);
    test_int(ecs_shell_task_resume(task), EcsScriptTaskDone);

    const ecs_shell_result_t *r = ecs_shell_task_result(task);
    const ecs_value_t *v = ecs_vec_first_t(&r->results, ecs_value_t);
    test_uint(v->type, ecs_id(ecs_i32_t));
    test_int(*(int32_t*)v->ptr, 9);
    ecs_shell_task_free(task);

    ecs_fini(world);
}
