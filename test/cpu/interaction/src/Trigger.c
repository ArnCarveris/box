/**
 * @file Trigger.c
 * @brief The triggers of interactions: clicks, hovers, Use near an interactor, ranges, timers.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include <box_render_null.h>

void Trigger_click(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.camera\n"
        "using box.view\n"
        "using box.interaction\n"
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "view { View: {camera: camera} }\n"
        "door {\n"
        "  Position: {0, 0, 0}\n"
        "  box.geometry.Box: {2, 2, 2}\n"
        "  Interaction: {\n"
        "    triggers: [{event: InteractionClick}],\n"
        "    states: [{name: \"closed\"}, {name: \"open\"}]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t door = ecs_lookup(world, "door");
    ecs_progress(world, 0);
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, door), 1);

    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, door), 0);

    ecs_os_free(box_command_run(world, s, "mouse_click left [100, 100]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, door), 0);
    test_int(ecs_get(world, door, InteractionStatus)->entered, 2);

    ecs_fini(world);
}

void Trigger_click_child(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.camera\n"
        "using box.view\n"
        "using box.interaction\n"
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "view { View: {camera: camera} }\n"
        "door {\n"
        "  Position: {0, 0, 0}\n"
        "  leaf {\n"
        "    Position: {0, 0, 0}\n"
        "    box.geometry.Box: {2, 2, 2}\n"
        "  }\n"
        "  Interaction: {\n"
        "    triggers: [{event: InteractionClick}],\n"
        "    states: [{name: \"closed\"}, {name: \"open\"}]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t door = ecs_lookup(world, "door");
    ecs_progress(world, 0);
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, door), 1);

    ecs_fini(world);
}

void Trigger_click_range(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.camera\n"
        "using box.view\n"
        "using box.interaction\n"
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "view { View: {camera: camera} }\n"
        "player {\n"
        "  Position: {20, 0, 0}\n"
        "  Interactor\n"
        "}\n"
        "bell {\n"
        "  Position: {0, 0, 0}\n"
        "  box.geometry.Box: {2, 2, 2}\n"
        "  Interaction: {\n"
        "    triggers: [{event: InteractionClick, radius: 3}],\n"
        "    states: [{name: \"still\"}, {name: \"ringing\"}]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t bell = ecs_lookup(world, "bell");
    ecs_entity_t player = ecs_lookup(world, "player");
    ecs_progress(world, 0);
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, bell), 0);

    ecs_set(world, player, Position, {2, 0, 0});
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, bell), 1);

    ecs_delete(world, player);
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, bell), 1);

    ecs_fini(world);
}

void Trigger_click_from_state(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.camera\n"
        "using box.view\n"
        "using box.interaction\n"
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "view { View: {camera: camera} }\n"
        "door {\n"
        "  Position: {0, 0, 0}\n"
        "  box.geometry.Box: {2, 2, 2}\n"
        "  Interaction: {\n"
        "    initial: \"locked\",\n"
        "    triggers: [\n"
        "      {event: InteractionClick, from: \"closed\", to: \"open\"},\n"
        "      {event: InteractionClick, from: \"open\", to: \"closed\"}\n"
        "    ],\n"
        "    states: [{name: \"closed\"}, {name: \"open\"}, {name: \"locked\"}]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t door = ecs_lookup(world, "door");
    ecs_progress(world, 0);
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, door), 2);

    box_interaction_go(world, door, "closed");
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, door), 1);

    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, door), 0);

    ecs_fini(world);
}

void Trigger_hover(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.camera\n"
        "using box.view\n"
        "using box.interaction\n"
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "view { View: {camera: camera} }\n"
        "sign {\n"
        "  Position: {0, 0, 0}\n"
        "  box.geometry.Box: {2, 2, 2}\n"
        "  Interaction: {\n"
        "    triggers: [\n"
        "      {event: InteractionHover, to: \"lit\"},\n"
        "      {event: InteractionUnhover, to: \"dark\"}\n"
        "    ],\n"
        "    states: [{name: \"dark\"}, {name: \"lit\"}]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t sign = ecs_lookup(world, "sign");
    ecs_progress(world, 0);
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_move [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, sign), 1);

    ecs_os_free(box_command_run(world, s, "mouse_move [100, 100]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, sign), 0);
    test_int(ecs_get(world, sign, InteractionStatus)->entered, 2);

    ecs_fini(world);
}

void Trigger_use_in_range(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "player {\n"
        "  Position: {5, 0, 0}\n"
        "  Interactor\n"
        "}\n"
        "lantern {\n"
        "  Position: {0, 0, 0}\n"
        "  Interaction: {\n"
        "    triggers: [{event: InteractionUse, radius: 2}],\n"
        "    states: [{name: \"dark\"}, {name: \"lit\"}]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t lantern = ecs_lookup(world, "lantern");
    ecs_entity_t player = ecs_lookup(world, "player");
    ecs_progress(world, 0);
    box_input_key_press(world, KeyE, 1);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, lantern), 0);

    ecs_set(world, player, Position, {1, 0, 0});
    ecs_progress(world, 0);
    box_input_key_press(world, KeyE, 1);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, lantern), 1);

    box_input_key_press(world, KeyE, 3);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, lantern), 0);
    test_int(ecs_get(world, lantern, InteractionStatus)->entered, 2);

    ecs_fini(world);
}

void Trigger_use_nearest(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "prefab Lever {\n"
        "  Interaction: {\n"
        "    triggers: [{event: InteractionUse, radius: 5}],\n"
        "    states: [{name: \"up\"}, {name: \"down\"}]\n"
        "  }\n"
        "}\n"
        "player {\n"
        "  Position: {1, 0, 0}\n"
        "  Interactor\n"
        "}\n"
        "near : Lever { Position: {0, 0, 0} }\n"
        "far : Lever { Position: {3, 0, 0} }\n" }) != 0);

    ecs_entity_t near_ = ecs_lookup(world, "near");
    ecs_entity_t far_ = ecs_lookup(world, "far");
    ecs_entity_t player = ecs_lookup(world, "player");
    ecs_progress(world, 0);
    box_input_key_press(world, KeyE, 1);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, near_), 1);
    test_int(box_interaction_state(world, far_), 0);

    ecs_set(world, player, Position, {2.5, 0, 0});
    ecs_progress(world, 0);
    box_input_key_press(world, KeyE, 1);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, near_), 1);
    test_int(box_interaction_state(world, far_), 1);

    ecs_fini(world);
}

void Trigger_use_look(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "prefab Chest {\n"
        "  box.geometry.Box: {1, 1, 1}\n"
        "  Interaction: {\n"
        "    triggers: [{event: InteractionUse, radius: 10, look: true}],\n"
        "    states: [{name: \"shut\"}, {name: \"open\"}]\n"
        "  }\n"
        "}\n"
        "player {\n"
        "  Position: {0, 0, 5}\n"
        "  Rotation: {0, 0, 0}\n"
        "  Interactor\n"
        "  body {\n"
        "    Position: {0, 0, 0}\n"
        "    box.geometry.Box: {1, 1, 1}\n"
        "  }\n"
        "}\n"
        "ahead : Chest { Position: {0, 0, 0} }\n"
        "aside : Chest { Position: {3, 0, 5} }\n" }) != 0);

    ecs_entity_t ahead = ecs_lookup(world, "ahead");
    ecs_entity_t aside = ecs_lookup(world, "aside");
    ecs_entity_t player = ecs_lookup(world, "player");
    ecs_progress(world, 0);
    box_input_key_press(world, KeyE, 1);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, ahead), 1);
    test_int(box_interaction_state(world, aside), 0);

    ecs_set(world, player, Rotation, {0, -1.5707963f, 0});
    ecs_progress(world, 0);
    box_input_key_press(world, KeyE, 1);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, ahead), 1);
    test_int(box_interaction_state(world, aside), 1);

    ecs_fini(world);
}

void Trigger_use_custom_action(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.input\n"
        "using box.interaction\n"
        "ring {\n"
        "  Action: {}\n"
        "  Binding: {key: R}\n"
        "}\n"
        "bell {\n"
        "  Position: {0, 0, 0}\n"
        "  Interaction: {\n"
        "    triggers: [{event: InteractionUse, action: ring}],\n"
        "    states: [{name: \"still\"}, {name: \"ringing\"}]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t bell = ecs_lookup(world, "bell");
    ecs_progress(world, 0);
    box_input_key_press(world, KeyE, 1);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, bell), 0);

    box_input_key_press(world, KeyR, 1);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, bell), 1);

    ecs_fini(world);
}

void Trigger_enter_leave(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "player {\n"
        "  Position: {10, 0, 0}\n"
        "  Interactor\n"
        "}\n"
        "bridge {\n"
        "  Position: {0, 0, 0}\n"
        "  Rotation: {0, 0, 0}\n"
        "  Interaction: {\n"
        "    triggers: [\n"
        "      {event: InteractionEnter, radius: 4, to: \"down\"},\n"
        "      {event: InteractionLeave, radius: 4, to: \"up\"}\n"
        "    ],\n"
        "    states: [\n"
        "      {name: \"up\", set: [{value: {Rotation: {0, 0, 0}}}]},\n"
        "      {name: \"down\", set: [{value: {Rotation: {1.5, 0, 0}}}]}\n"
        "    ]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t bridge = ecs_lookup(world, "bridge");
    ecs_entity_t player = ecs_lookup(world, "player");
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, bridge), 0);
    test_int(ecs_get(world, bridge, InteractionStatus)->entered, 0);

    ecs_set(world, player, Position, {2, 0, 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, bridge), 1);
    test_flt(ecs_get(world, bridge, Rotation)->x, 1.5f);

    ecs_set(world, player, Position, {3, 0, 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_get(world, bridge, InteractionStatus)->entered, 1);

    ecs_set(world, player, Position, {10, 0, 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, bridge), 0);
    test_flt(ecs_get(world, bridge, Rotation)->x, 0);
    test_int(ecs_get(world, bridge, InteractionStatus)->entered, 2);

    ecs_fini(world);
}

void Trigger_enter_extent(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "player {\n"
        "  Position: {0, 0, 2.5}\n"
        "  Interactor\n"
        "}\n"
        "gate {\n"
        "  Position: {0, 0, 0}\n"
        "  Rotation: {0, 1.5707963, 0}\n"
        "  Interaction: {\n"
        "    triggers: [\n"
        "      {event: InteractionEnter, extent: {2, 2, 6}, to: \"open\"},\n"
        "      {event: InteractionLeave, extent: {2, 2, 6}, to: \"closed\"}\n"
        "    ],\n"
        "    states: [{name: \"closed\"}, {name: \"open\"}]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t gate = ecs_lookup(world, "gate");
    ecs_entity_t player = ecs_lookup(world, "player");
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, gate), 0);

    ecs_set(world, player, Position, {2.5, 0, 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, gate), 1);

    ecs_set(world, player, Position, {2.5, 1.5, 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, gate), 0);

    ecs_fini(world);
}

void Trigger_timer(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.interaction\n"
        "door {\n"
        "  Interaction: {\n"
        "    triggers: [{event: InteractionTimer, from: \"open\", to: \"closed\", delay: 1}],\n"
        "    states: [{name: \"closed\"}, {name: \"open\"}]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t door = ecs_lookup(world, "door");
    ecs_progress(world, 0.5f);
    ecs_progress(world, 0.6f);
    test_int(box_interaction_state(world, door), 0);

    box_interaction_go(world, door, "open");
    ecs_progress(world, 0.5f);
    test_int(box_interaction_state(world, door), 1);
    test_flt(ecs_get(world, door, InteractionStatus)->time, 0.5f);
    ecs_progress(world, 0.6f);
    test_int(box_interaction_state(world, door), 0);
    ecs_progress(world, 2);
    test_int(box_interaction_state(world, door), 0);
    test_int(ecs_get(world, door, InteractionStatus)->entered, 2);

    ecs_fini(world);
}

void Trigger_timer_restore(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.interaction\n"
        "door {\n"
        "  Interaction: {\n"
        "    triggers: [{event: InteractionTimer, from: \"open\", to: \"closed\", delay: 1}],\n"
        "    states: [{name: \"closed\"}, {name: \"open\"}]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t door = ecs_lookup(world, "door");
    box_interaction_go(world, door, "open");
    ecs_progress(world, 0.5f);
    InteractionStatus *saved = ecs_ptr_new(world, ecs_id(InteractionStatus));
    ecs_ptr_copy(world, ecs_id(InteractionStatus), saved, ecs_get(world, door, InteractionStatus));
    ecs_progress(world, 0.6f);
    test_int(box_interaction_state(world, door), 0);
    ecs_progress(world, 1);

    ecs_set_id(world, door, ecs_id(InteractionStatus), sizeof(InteractionStatus), saved);
    test_int(box_interaction_state(world, door), 1);
    ecs_progress(world, 0.3f);
    test_int(box_interaction_state(world, door), 1);
    ecs_progress(world, 0.3f);
    test_int(box_interaction_state(world, door), 0);

    ecs_ptr_free(world, ecs_id(InteractionStatus), saved);
    ecs_fini(world);
}

void Trigger_paused(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "player {\n"
        "  Position: {10, 0, 0}\n"
        "  Interactor\n"
        "}\n"
        "door {\n"
        "  Position: {0, 0, 0}\n"
        "  Interaction: {\n"
        "    triggers: [\n"
        "      {event: InteractionTimer, from: \"open\", to: \"closed\", delay: 1},\n"
        "      {event: InteractionUse},\n"
        "      {event: InteractionEnter, radius: 2, to: \"open\"}\n"
        "    ],\n"
        "    states: [{name: \"closed\"}, {name: \"open\"}]\n"
        "  }\n"
        "}\n"
        "menu {\n"
        "  box.types.UnscaledTime\n"
        "  Interaction: {\n"
        "    triggers: [{event: InteractionTimer, from: \"shown\", to: \"hidden\", delay: 1}],\n"
        "    states: [{name: \"hidden\"}, {name: \"shown\"}]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t door = ecs_lookup(world, "door");
    ecs_entity_t menu = ecs_lookup(world, "menu");
    ecs_entity_t player = ecs_lookup(world, "player");
    box_interaction_go(world, door, "open");
    box_interaction_go(world, menu, "shown");
    ecs_progress(world, 0);
    ecs_singleton_set(world, GameClock, { .paused = true, .scale = 1 });
    ecs_progress(world, 2);
    ecs_progress(world, 2);
    test_int(box_interaction_state(world, door), 1);
    test_int(box_interaction_state(world, menu), 0);

    box_input_key_press(world, KeyE, 1);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, door), 1);

    box_interaction_go(world, door, "closed");
    ecs_set(world, player, Position, {1, 0, 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, door), 0);

    ecs_singleton_set(world, GameClock, { .paused = false, .scale = 1 });
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(box_interaction_state(world, door), 1);

    ecs_fini(world);
}
