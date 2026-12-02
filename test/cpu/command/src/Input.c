/**
 * @file Input.c
 * @brief Tests for the key, mouse, input and action commands.
 */

#include <box.h>
#include <bake_test.h>
#include <string.h>

void Input_key_press(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = true;
    char *out = box_command_run(world, s, "key_press W", &error);
    test_bool(error, false);
    test_str(out, "2");
    ecs_os_free(out);

    ecs_progress(world, 0);
    const Input *in = ecs_singleton_get(world, Input);
    test_bool(in->keys[KeyW].down, true);
    test_bool(in->keys[KeyW].pressed, true);

    ecs_progress(world, 0);
    in = ecs_singleton_get(world, Input);
    test_bool(in->keys[KeyW].down, false);
    test_bool(in->keys[KeyW].released, true);

    ecs_fini(world);
}

void Input_key_press_dur(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "key_press space 3", NULL));

    int32_t i;
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
        test_bool(ecs_singleton_get(world, Input)->keys[KeySpace].down, true);
    }

    ecs_progress(world, 0);
    test_bool(ecs_singleton_get(world, Input)->keys[KeySpace].down, false);

    ecs_fini(world);
}

void Input_errors(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = true;
    char *out = box_command_run(world, s, "input_wait", &error);
    test_bool(error, false);
    test_str(out, "0");
    ecs_os_free(out);
    error = true;
    out = box_command_run(world, s, "action_list", &error);
    test_bool(error, false);
    test_str(out, "");
    ecs_os_free(out);

    ecs_entity_t a = ecs_entity(world, { .name = "controls.Jump" });
    ecs_set(world, a, Action, { 0 });
    ecs_entity_t b = ecs_entity(world, { .name = "menu.Jump" });
    ecs_set(world, b, Action, { 0 });
    ecs_entity(world, { .name = "Thing" });

    const char *lines[][2] = {
        { "key_press Nope", "error: unknown key 'Nope'" },
        { "key_press W -2", "error: dur: negative frame count -2" },
        { "mouse_move [10]", "error: pos: invalid position '[10]'" },
        { "mouse_move [10, 20, 30]", NULL },
        { "mouse_move here", NULL },
        { "mouse_button W true", "error: unknown button 'W'" },
        { "mouse_button left maybe", NULL },
        { "mouse_drag left [0, 0] nowhere", "error: to: invalid position 'nowhere'" },
        { "mouse_drag Space [0, 0] [1, 1]", "error: unknown button 'Space'" },
        { "mouse_drag left [0, 0] [1, 1] -1", "error: steps: negative frame count -1" },
        { "input_focus maybe", NULL },
        { "input_focus", NULL },
        { "action_down Jump", "error: ambiguous action 'Jump', 2 match" },
        { "action_press Nope", "error: no action 'Nope'" },
        { "action_up Thing", "error: 'Thing' is not an action" },
        { "action_drag Nope [0, 0] [1, 1]", "error: no action 'Nope'" }
    };

    for (int32_t i = 0; i < (int32_t)(sizeof(lines) / sizeof(lines[0])); i ++) {
        error = false;
        out = box_command_run(world, s, lines[i][0], &error);
        test_bool(error, true);
        if (lines[i][1]) {
            test_str(out, lines[i][1]);
        }

        ecs_os_free(out);
    }

    test_int(box_input_pending(world), 0);

    ecs_fini(world);
}

void Input_key_down_up(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "key_down ArrowLeft", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_bool(ecs_singleton_get(world, Input)->keys[KeyLeft].down, true);

    ecs_os_free(box_command_run(world, s, "key_up ArrowLeft", NULL));
    ecs_progress(world, 0);
    test_bool(ecs_singleton_get(world, Input)->keys[KeyLeft].down, false);
    test_bool(ecs_singleton_get(world, Input)->keys[KeyLeft].released, true);

    ecs_fini(world);
}

void Input_key_type(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = true;
    char *out = box_command_run(world, s, "key_type \"h i\"", &error);
    test_bool(error, false);
    ecs_os_free(out);

    ecs_progress(world, 0);
    const Input *in = ecs_singleton_get(world, Input);
    test_str(in->text, "h");
    test_bool(in->keys[KeyH].down, true);

    ecs_progress(world, 0);
    in = ecs_singleton_get(world, Input);
    test_str(in->text, " ");
    test_bool(in->keys[KeyH].down, false);
    test_bool(in->keys[KeySpace].down, true);

    ecs_progress(world, 0);
    test_str(ecs_singleton_get(world, Input)->text, "i");

    ecs_progress(world, 0);
    in = ecs_singleton_get(world, Input);
    test_str(in->text, "");
    test_bool(in->keys[KeyI].down, false);
    test_int(box_input_pending(world), 0);

    ecs_fini(world);
}

void Input_key_type_dur(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "key_type ab 2", NULL));

    ecs_progress(world, 0);
    test_str(ecs_singleton_get(world, Input)->text, "a");
    ecs_progress(world, 0);
    test_str(ecs_singleton_get(world, Input)->text, "");
    test_bool(ecs_singleton_get(world, Input)->keys[KeyA].down, true);
    ecs_progress(world, 0);
    test_str(ecs_singleton_get(world, Input)->text, "b");
    test_bool(ecs_singleton_get(world, Input)->keys[KeyA].down, false);

    ecs_fini(world);
}

void Input_mouse_move(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = true;
    char *out = box_command_run(world, s, "mouse_move [10, 20.5]", &error);
    test_bool(error, false);
    test_str(out, "1");
    ecs_os_free(out);

    ecs_progress(world, 0);
    const Input *in = ecs_singleton_get(world, Input);
    test_flt(in->mouse.position[0], 10);
    test_flt(in->mouse.position[1], 20.5);
    test_bool(in->mouse.pinned, true);

    ecs_os_free(box_command_run(world, s, "mouse_move 30,40", NULL));
    ecs_progress(world, 0);
    in = ecs_singleton_get(world, Input);
    test_flt(in->mouse.position[0], 30);
    test_flt(in->mouse.position[1], 40);
    test_flt(in->mouse.delta[0], 20);
    test_flt(in->mouse.delta[1], 19.5);

    ecs_fini(world);
}

void Input_mouse_move_normalized(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_input_queue(world, &(InputEvent){ .kind = InputResize, .value = { 200, 100 } });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_move {0.5 0.25} true", NULL));

    ecs_progress(world, 0);
    const Input *in = ecs_singleton_get(world, Input);
    test_flt(in->mouse.position[0], 100);
    test_flt(in->mouse.position[1], 25);

    ecs_fini(world);
}

void Input_mouse_sweep(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = true;
    char *out = box_command_run(world, s, "mouse_sweep [0, 0] [100, 0] 4 4", &error);
    test_bool(error, false);
    ecs_os_free(out);

    float expect[] = { 0, 25, 50, 75, 100 };
    int32_t i;
    for (i = 0; i < 5; i ++) {
        ecs_progress(world, 0);
        test_flt(ecs_singleton_get(world, Input)->mouse.position[0], expect[i]);
    }

    test_int(box_input_pending(world), 0);

    ecs_fini(world);
}

void Input_mouse_sweep_default_steps(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_sweep [0, 0] [0, 100]", NULL));

    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_flt(ecs_singleton_get(world, Input)->mouse.position[1], 10);

    int32_t i;
    for (i = 0; i < 9; i ++) {
        ecs_progress(world, 0);
    }

    test_flt(ecs_singleton_get(world, Input)->mouse.position[1], 100);
    test_int(box_input_pending(world), 0);

    ecs_fini(world);
}

void Input_mouse_release(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_move [1, 2]", NULL));
    ecs_progress(world, 0);
    test_bool(ecs_singleton_get(world, Input)->mouse.pinned, true);

    bool error = true;
    char *out = box_command_run(world, s, "mouse_release", &error);
    test_bool(error, false);
    ecs_os_free(out);

    ecs_progress(world, 0);
    test_bool(ecs_singleton_get(world, Input)->mouse.pinned, false);

    ecs_fini(world);
}

void Input_mouse_button(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_button left true", NULL));
    ecs_os_free(box_command_run(world, s, "mouse_button MouseRight true", NULL));
    ecs_progress(world, 0);
    const Input *in = ecs_singleton_get(world, Input);
    test_bool(in->keys[KeyMouseLeft].down, true);
    test_bool(in->keys[KeyMouseRight].down, true);
    test_bool(in->keys[KeyLeft].down, false);

    ecs_os_free(box_command_run(world, s, "mouse_button Left false", NULL));
    ecs_progress(world, 0);
    in = ecs_singleton_get(world, Input);
    test_bool(in->keys[KeyMouseLeft].down, false);
    test_bool(in->keys[KeyMouseRight].down, true);

    ecs_fini(world);
}

void Input_mouse_click(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = true;
    char *out = box_command_run(world, s, "mouse_click right [5, 6]", &error);
    test_bool(error, false);
    ecs_os_free(out);

    ecs_progress(world, 0);
    const Input *in = ecs_singleton_get(world, Input);
    test_flt(in->mouse.position[0], 5);
    test_flt(in->mouse.position[1], 6);
    test_bool(in->keys[KeyMouseRight].pressed, true);

    ecs_progress(world, 0);
    test_bool(ecs_singleton_get(world, Input)->keys[KeyMouseRight].released, true);

    ecs_fini(world);
}

void Input_mouse_click_no_pos(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click left", NULL));
    ecs_progress(world, 0);
    const Input *in = ecs_singleton_get(world, Input);
    test_bool(in->keys[KeyMouseLeft].pressed, true);
    test_bool(in->mouse.pinned, false);

    ecs_fini(world);
}

void Input_mouse_click_dur(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click middle - 3", NULL));
    test_assert(box_input_pending(world) > 0);

    int32_t i;
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
        test_bool(ecs_singleton_get(world, Input)->keys[KeyMouseMiddle].down, true);
    }

    ecs_progress(world, 0);
    test_bool(ecs_singleton_get(world, Input)->keys[KeyMouseMiddle].down, false);
    test_bool(ecs_singleton_get(world, Input)->mouse.pinned, false);

    ecs_fini(world);
}

void Input_mouse_drag(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = true;
    char *out = box_command_run(world, s, "mouse_drag left [0, 0] [10, 0] 2 2", &error);
    test_bool(error, false);
    ecs_os_free(out);

    ecs_progress(world, 0);
    const Input *in = ecs_singleton_get(world, Input);
    test_flt(in->mouse.position[0], 0);
    test_bool(in->keys[KeyMouseLeft].pressed, true);

    ecs_progress(world, 0);
    test_flt(ecs_singleton_get(world, Input)->mouse.position[0], 5);
    ecs_progress(world, 0);
    in = ecs_singleton_get(world, Input);
    test_flt(in->mouse.position[0], 10);
    test_bool(in->keys[KeyMouseLeft].down, true);

    ecs_progress(world, 0);
    test_bool(ecs_singleton_get(world, Input)->keys[KeyMouseLeft].released, true);

    ecs_fini(world);
}

void Input_mouse_scroll(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_scroll 0 -1.5", NULL));
    ecs_progress(world, 0);
    const Input *in = ecs_singleton_get(world, Input);
    test_flt(in->mouse.scroll[0], 0);
    test_flt(in->mouse.scroll[1], -1.5);

    ecs_progress(world, 0);
    test_flt(ecs_singleton_get(world, Input)->mouse.scroll[1], 0);

    ecs_fini(world);
}

void Input_input_reset(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "key_down W", NULL));
    ecs_os_free(box_command_run(world, s, "mouse_move [3, 4]", NULL));
    ecs_progress(world, 0);
    test_bool(ecs_singleton_get(world, Input)->keys[KeyW].down, true);

    ecs_os_free(box_command_run(world, s, "key_type hello", NULL));
    test_assert(box_input_pending(world) > 0);

    bool error = true;
    char *out = box_command_run(world, s, "input_reset", &error);
    test_bool(error, false);
    test_str(out, "1");
    ecs_os_free(out);

    ecs_progress(world, 0);
    const Input *in = ecs_singleton_get(world, Input);
    test_bool(in->keys[KeyW].down, false);
    test_bool(in->keys[KeyW].released, true);
    test_bool(in->mouse.pinned, false);
    test_str(in->text, "");
    test_int(box_input_pending(world), 0);

    ecs_fini(world);
}

void Input_input_focus(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "key_down W", NULL));
    ecs_progress(world, 0);

    bool error = true;
    char *out = box_command_run(world, s, "input_focus false", &error);
    test_bool(error, false);
    ecs_os_free(out);

    ecs_progress(world, 0);
    const Input *in = ecs_singleton_get(world, Input);
    test_bool(in->focused, false);
    test_bool(in->keys[KeyW].down, false);

    ecs_os_free(box_command_run(world, s, "input_focus true", NULL));
    ecs_progress(world, 0);
    test_bool(ecs_singleton_get(world, Input)->focused, true);

    ecs_fini(world);
}

void Input_input_wait_pending(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "key_press W 3", NULL));

    char *out = box_command_run(world, s, "input_wait", NULL);
    test_str(out, "4");
    ecs_os_free(out);

    ecs_progress(world, 0);
    out = box_command_run(world, s, "input_wait", NULL);
    test_str(out, "3");
    ecs_os_free(out);

    int32_t i;
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
    }

    out = box_command_run(world, s, "input_wait", NULL);
    test_str(out, "0");
    ecs_os_free(out);
    test_bool(ecs_singleton_get(world, Input)->keys[KeyW].released, true);

    ecs_fini(world);
}

void Input_input_wait_sweep(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_sweep [0, 0] [8, 0] 4 8", NULL));

    char *out = box_command_run(world, s, "input_wait", NULL);
    test_str(out, "9");
    ecs_os_free(out);

    int32_t i;
    for (i = 0; i < 9; i ++) {
        test_assert(box_input_pending(world) > 0);
        ecs_progress(world, 0);
    }

    out = box_command_run(world, s, "input_wait", NULL);
    test_str(out, "0");
    ecs_os_free(out);
    test_flt(ecs_singleton_get(world, Input)->mouse.position[0], 8);

    ecs_fini(world);
}

void Input_action_press(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t jump = ecs_entity(world, { .name = "Jump" });
    ecs_set(world, jump, Action, { .description = "Jump up" });

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = true;
    char *out = box_command_run(world, s, "action_press Jump", &error);
    test_bool(error, false);
    test_str(out, "2");
    ecs_os_free(out);

    ecs_progress(world, 0);
    const ActionState *st = ecs_get(world, jump, ActionState);
    test_bool(st->down, true);
    test_bool(st->pressed, true);

    ecs_progress(world, 0);
    st = ecs_get(world, jump, ActionState);
    test_bool(st->down, false);
    test_bool(st->released, true);

    ecs_fini(world);
}

void Input_action_press_dur(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t jump = ecs_entity(world, { .name = "Jump" });
    ecs_set(world, jump, Action, { 0 });

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "action_press Jump 3", NULL));

    int32_t i;
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
        test_bool(ecs_get(world, jump, ActionState)->down, true);
    }

    ecs_progress(world, 0);
    test_bool(ecs_get(world, jump, ActionState)->down, false);

    ecs_fini(world);
}

void Input_action_down_up(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t fire = ecs_entity(world, { .name = "Fire" });
    ecs_set(world, fire, Action, { 0 });

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "action_down Fire", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    const ActionState *st = ecs_get(world, fire, ActionState);
    test_bool(st->down, true);
    test_bool(st->pressed, false);

    ecs_os_free(box_command_run(world, s, "action_up Fire", NULL));
    ecs_progress(world, 0);
    st = ecs_get(world, fire, ActionState);
    test_bool(st->down, false);
    test_bool(st->released, true);

    ecs_fini(world);
}

void Input_action_by_name(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t jump = ecs_entity(world, { .name = "controls.Jump" });
    ecs_set(world, jump, Action, { 0 });

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = true;
    char *out = box_command_run(world, s, "action_down Jump", &error);
    test_bool(error, false);
    ecs_os_free(out);

    ecs_os_free(box_command_run(world, s, "action_press controls.Jump", &error));
    test_bool(error, false);

    ecs_progress(world, 0);
    test_bool(ecs_get(world, jump, ActionState)->down, true);

    ecs_fini(world);
}

void Input_action_relative_to_cwd(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t a = ecs_entity(world, { .name = "controls.Jump" });
    ecs_set(world, a, Action, { 0 });
    ecs_entity_t b = ecs_entity(world, { .name = "menu.Jump" });
    ecs_set(world, b, Action, { 0 });

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "cd menu", NULL));
    bool error = true;
    char *out = box_command_run(world, s, "action_down Jump", &error);
    test_bool(error, false);
    ecs_os_free(out);

    ecs_progress(world, 0);
    test_bool(ecs_get(world, a, ActionState)->down, false);
    test_bool(ecs_get(world, b, ActionState)->down, true);

    ecs_fini(world);
}

void Input_action_prefab_ignored(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t p = ecs_entity(world, { .name = "map.Jump" });
    ecs_add_id(world, p, EcsPrefab);
    ecs_set(world, p, Action, { 0 });

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out = box_command_run(world, s, "action_down Jump", &error);
    test_bool(error, true);
    test_str(out, "error: no action 'Jump'");
    ecs_os_free(out);

    out = box_command_run(world, s, "action_list", NULL);
    test_str(out, "");
    ecs_os_free(out);

    ecs_fini(world);
}

void Input_action_drag(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t pan = ecs_entity(world, { .name = "Pan" });
    ecs_set(world, pan, Action, { 0 });

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = true;
    char *out = box_command_run(world, s, "action_drag Pan [0, 0] [10, 4] 2 2", &error);
    test_bool(error, false);
    ecs_os_free(out);

    ecs_progress(world, 0);
    const ActionState *st = ecs_get(world, pan, ActionState);
    test_bool(st->pressed, true);
    test_flt(st->drag[0], 0);

    ecs_progress(world, 0);
    ecs_progress(world, 0);
    st = ecs_get(world, pan, ActionState);
    test_bool(st->down, true);
    test_flt(st->drag[0], 10);
    test_flt(st->drag[1], 4);

    ecs_progress(world, 0);
    test_bool(ecs_get(world, pan, ActionState)->released, true);
    test_int(box_input_pending(world), 0);

    ecs_fini(world);
}

void Input_action_list(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t jump = ecs_entity(world, { .name = "controls.Jump" });
    ecs_set(world, jump, Action, { .description = "Jump up" });
    ecs_entity_t fire = ecs_entity(world, { .name = "controls.Fire" });
    ecs_set(world, fire, Action, { 0 });

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "action_down Fire", NULL));
    ecs_progress(world, 0);

    bool error = true;
    char *out = box_command_run(world, s, "action_list", &error);
    test_bool(error, false);
    test_str(out, "controls.Fire (down)\ncontrols.Jump: Jump up");
    ecs_os_free(out);

    ecs_fini(world);
}

void Input_not_imported(void) {
    // input/commands
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxApp);
    ECS_IMPORT(world, BoxCommand);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out = box_command_run(world, s, "key_press W", &error);
    test_bool(error, true);
    test_str(out, "error: unknown command 'key_press'");
    ecs_os_free(out);

    out = box_command_run(world, s, "action_list", &error);
    test_bool(error, true);
    ecs_os_free(out);

    ecs_fini(world);
}

