/**
 * @file Interaction.c
 * @brief The Interaction component in scripts, its states and effects, prefabs and its status.
 */

#include <box.h>
#include <bake_test.h>
#include "animation.h"

void Interaction_script_literal(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "door {\n"
        "  Position: {0, 0, 0}\n"
        "  Rotation: {0, 0, 0}\n"
        "  Interaction: {\n"
        "    initial: \"closed\",\n"
        "    triggers: [{event: InteractionClick}, {event: InteractionUse, radius: 2}],\n"
        "    states: [\n"
        "      {name: \"closed\", set: [{value: {Rotation: {0, 0, 0}}}]},\n"
        "      {name: \"open\", set: [{value: {Rotation: {0, 1.5, 0}}}]}\n"
        "    ]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t door = ecs_lookup(world, "door");
    const Interaction *in = ecs_get(world, door, Interaction);
    test_assert(in != NULL);
    test_str(in->initial, "closed");
    test_int(ecs_vec_count(&in->triggers), 2);
    const InteractionTrigger *t = ecs_vec_first_t(&in->triggers, InteractionTrigger);
    test_int(t[0].event, InteractionClick);
    test_int(t[1].event, InteractionUse);
    test_flt(t[1].radius, 2);
    test_int(ecs_vec_count(&in->states), 2);
    const InteractionState *s = ecs_vec_get_t(&in->states, InteractionState, 1);
    test_str(s->name, "open");
    test_int(ecs_vec_count(&s->set), 1);
    const InteractionSet *set = ecs_vec_first_t(&s->set, InteractionSet);
    test_uint(set->value.type, ecs_id(Rotation));
    test_flt(((Rotation*)set->value.ptr)->y, 1.5f);
    test_uint(set->target, 0);
    test_int(ecs_vec_count(&s->sounds), 0);

    ecs_fini(world);
}

void Interaction_serialize_round_trip(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "gate { Position: {0, 0, 0} }\n"
        "lever {\n"
        "  Interaction: {\n"
        "    triggers: [{event: InteractionUse, from: \"up\", to: \"down\", radius: 2}],\n"
        "    states: [\n"
        "      {name: \"up\", send: [{target: gate, state: \"closed\"}]},\n"
        "      {name: \"down\", set: [{value: {Position: {0, 3, 0}}, target: gate}],\n"
        "        sounds: [{file: \"clank.wav\", volume: 0.5}],\n"
        "        enable: [{target: gate, enabled: false}]}\n"
        "    ]\n"
        "  }\n"
        "}\n" }) != 0);

    char *text = NULL;
    ecs_value_t v = { .type = ecs_id(ecs_string_t), .ptr = &text };
    test_assert(ecs_expr_run(world,
        "box.interaction.append(lever, \"triggers\", 0)", &v, NULL) != NULL);
    test_assert(text != NULL);
    test_assert(strstr(text, "Position: {x: 0, y: 3, z: 0}") != NULL);
    test_assert(strstr(text, "target: gate") != NULL);
    test_assert(strstr(text, "null") == NULL);

    char *code = flecs_asprintf(
        "using box.interaction\ncopy { Interaction: %s }\n", text);
    test_assert(ecs_script(world, { .code = code }) != 0);
    ecs_entity_t copy = ecs_lookup(world, "copy");
    char *again = ecs_ptr_to_expr(world, ecs_id(Interaction), ecs_get(world, copy, Interaction));
    test_str(again, text);

    const Interaction *in = ecs_get(world, copy, Interaction);
    test_int(ecs_vec_count(&in->triggers), 2);
    test_int(ecs_vec_get_t(&in->triggers, InteractionTrigger, 1)->event, InteractionClick);
    test_int(ecs_vec_count(&ecs_get(world, ecs_lookup(world, "lever"), Interaction)->triggers), 1);
    const InteractionState *down = ecs_vec_get_t(&in->states, InteractionState, 1);
    test_str(ecs_vec_first_t(&down->sounds, InteractionSound)->file, "clank.wav");
    test_flt(ecs_vec_first_t(&down->sounds, InteractionSound)->volume, 0.5f);
    test_uint(ecs_vec_first_t(&down->set, InteractionSet)->target, ecs_lookup(world, "gate"));

    ecs_os_free(again);
    ecs_os_free(code);
    ecs_os_free(text);
    ecs_fini(world);
}

void Interaction_text_round_trip(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t added = ecs_new(world);
    ecs_add(world, added, Interaction);
    char *text = ecs_ptr_to_expr(world, ecs_id(Interaction), ecs_get(world, added, Interaction));
    test_assert(strstr(text, "null") == NULL);
    char *code = flecs_asprintf("using box.interaction\na { Interaction: %s }\n", text);
    test_assert(ecs_script(world, { .code = code }) != 0);
    ecs_os_free(code);
    ecs_os_free(text);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "b {\n"
        "  Interaction: {\n"
        "    triggers: [{event: InteractionClick}],\n"
        "    states: [{name: \"x\", set: [{component: Position, member: \"x\", value: 1}], "
        "enable: [{}], remove: [{}], send: [{}], sounds: [{}]}, {}]\n"
        "  }\n"
        "}\n" }) != 0);
    ecs_entity_t b = ecs_lookup(world, "b");
    text = ecs_ptr_to_expr(world, ecs_id(Interaction), ecs_get(world, b, Interaction));
    test_assert(strstr(text, "null") == NULL);
    code = flecs_asprintf("using box.interaction\nc { Interaction: %s }\n", text);
    test_assert(ecs_script(world, { .code = code }) != 0);
    char *again = ecs_ptr_to_expr(world, ecs_id(Interaction),
        ecs_get(world, ecs_lookup(world, "c"), Interaction));
    test_str(again, text);

    ecs_os_free(again);
    ecs_os_free(code);
    ecs_os_free(text);
    ecs_fini(world);
}

void Interaction_implies_status(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t e = ecs_new(world);
    ecs_add(world, e, Interaction);
    test_assert(ecs_has(world, e, InteractionStatus));
    test_assert(ecs_has_id(world, e, Interactive));
    test_assert(ecs_get(world, e, InteractionStatus)->state == NULL);

    ecs_remove(world, e, Interaction);
    test_assert(!ecs_has(world, e, InteractionStatus));

    ecs_fini(world);
}

void Interaction_go_sets_value(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "door {\n"
        "  Rotation: {0, 0, 0}\n"
        "  Interaction: {\n"
        "    states: [\n"
        "      {name: \"closed\", set: [{value: {Rotation: {0, 0, 0}}}]},\n"
        "      {name: \"open\", set: [{value: {Rotation: {0, 1.5, 0}}}]}\n"
        "    ]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t door = ecs_lookup(world, "door");
    test_int(box_interaction_state(world, door), 0);
    test_bool(box_interaction_go(world, door, "open"), true);
    test_flt(ecs_get(world, door, Rotation)->y, 1.5f);
    test_int(box_interaction_state(world, door), 1);
    test_str(ecs_get(world, door, InteractionStatus)->state, "open");
    test_int(ecs_get(world, door, InteractionStatus)->entered, 1);

    test_bool(box_interaction_go(world, door, "closed"), true);
    test_flt(ecs_get(world, door, Rotation)->y, 0);
    test_int(ecs_get(world, door, InteractionStatus)->entered, 2);

    ecs_fini(world);
}

void Interaction_go_next_wraps(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "e {\n"
        "  Interaction: {states: [{name: \"a\"}, {name: \"b\"}, {name: \"c\"}]}\n"
        "}\n" }) != 0);

    ecs_entity_t e = ecs_lookup(world, "e");
    test_bool(box_interaction_go(world, e, NULL), true);
    test_int(box_interaction_state(world, e), 1);
    test_bool(box_interaction_go(world, e, ""), true);
    test_int(box_interaction_state(world, e), 2);
    test_bool(box_interaction_go(world, e, NULL), true);
    test_int(box_interaction_state(world, e), 0);

    ecs_fini(world);
}

void Interaction_go_unknown_state(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.interaction\n"
        "e { Interaction: {states: [{name: \"a\"}, {name: \"b\"}]} }\n"
        "plain {}\n" }) != 0);

    ecs_entity_t e = ecs_lookup(world, "e");
    test_bool(box_interaction_go(world, e, "nope"), false);
    test_int(box_interaction_state(world, e), 0);
    test_int(ecs_get(world, e, InteractionStatus)->entered, 0);
    test_bool(box_interaction_go(world, ecs_lookup(world, "plain"), NULL), false);
    test_int(box_interaction_state(world, ecs_lookup(world, "plain")), -1);

    ecs_fini(world);
}

void Interaction_initial_state(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.light\n"
        "using box.interaction\n"
        "lamp {\n"
        "  PointLight: {intensity: 10, range: 5}\n"
        "  Interaction: {\n"
        "    initial: \"on\",\n"
        "    states: [\n"
        "      {name: \"off\", set: [{value: {PointLight: {intensity: 0, range: 5}}}]},\n"
        "      {name: \"on\", set: [{value: {PointLight: {intensity: 10, range: 5}}}]}\n"
        "    ]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t lamp = ecs_lookup(world, "lamp");
    ecs_progress(world, 0.1f);
    test_int(box_interaction_state(world, lamp), 1);
    test_flt(ecs_get(world, lamp, PointLight)->intensity, 10);

    test_bool(box_interaction_go(world, lamp, NULL), true);
    test_int(box_interaction_state(world, lamp), 0);
    test_flt(ecs_get(world, lamp, PointLight)->intensity, 0);

    ecs_fini(world);
}

void Interaction_set_member(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.animation\n"
        "using box.interaction\n"
        "spin { Clip: {duration: 2} }\n"
        "mill {\n"
        "  Rotation: {0, 0, 0}\n"
        "  Animator: {clip: spin, speed: 2, time: 0.5, paused: true}\n"
        "  Interaction: {\n"
        "    states: [\n"
        "      {name: \"still\", set: [{component: Animator, member: \"paused\", "
        "value: true}]},\n"
        "      {name: \"spinning\", set: [{component: Animator, member: \"paused\", "
        "value: false}, {component: Rotation, member: \"z\", value: 0.25}]}\n"
        "    ]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t mill = ecs_lookup(world, "mill");
    test_bool(box_interaction_go(world, mill, "spinning"), true);
    const Animator *a = ecs_get(world, mill, Animator);
    test_bool(a->paused, false);
    test_flt(a->speed, 2);
    test_flt(a->time, 0.5f);
    test_assert(a->clip == ecs_lookup(world, "spin"));
    test_flt(ecs_get(world, mill, Rotation)->z, 0.25f);

    test_bool(box_interaction_go(world, mill, "still"), true);
    test_bool(ecs_get(world, mill, Animator)->paused, true);

    ecs_fini(world);
}

void Interaction_remove_effect(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.movement\n"
        "using box.interaction\n"
        "sails {\n"
        "  Rotation: {0, 0, 0}\n"
        "  Interaction: {\n"
        "    states: [\n"
        "      {name: \"still\", remove: [{component: AngularVelocity}]},\n"
        "      {name: \"spinning\", set: [{value: {AngularVelocity: {0, 0, 2}}}]}\n"
        "    ]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t sails = ecs_lookup(world, "sails");
    test_assert(!ecs_has(world, sails, AngularVelocity));
    box_interaction_go(world, sails, "spinning");
    test_flt(ecs_get(world, sails, AngularVelocity)->z, 2);
    ecs_progress(world, 0.5f);
    test_flt(ecs_get(world, sails, Rotation)->z, 1);

    box_interaction_go(world, sails, "still");
    test_assert(!ecs_has(world, sails, AngularVelocity));

    ecs_fini(world);
}

void Interaction_enable_effect(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "lantern {\n"
        "  Position: {0, 0, 0}\n"
        "  flame { Position: {0, 0.2, 0} }\n"
        "  Interaction: {\n"
        "    initial: \"lit\",\n"
        "    states: [\n"
        "      {name: \"dark\", enable: [{path: \"flame\", enabled: false}]},\n"
        "      {name: \"lit\", enable: [{path: \"flame\", enabled: true}]}\n"
        "    ]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t lantern = ecs_lookup(world, "lantern");
    ecs_entity_t flame = ecs_lookup(world, "lantern.flame");
    box_interaction_go(world, lantern, NULL);
    test_assert(ecs_has_id(world, flame, EcsDisabled));
    box_interaction_go(world, lantern, NULL);
    test_assert(!ecs_has_id(world, flame, EcsDisabled));

    ecs_fini(world);
}

void Interaction_send_effect(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "gate {\n"
        "  Position: {0, 0, 0}\n"
        "  Interaction: {\n"
        "    states: [\n"
        "      {name: \"closed\", set: [{value: {Position: {0, 0, 0}}}]},\n"
        "      {name: \"open\", set: [{value: {Position: {0, 3, 0}}}]}\n"
        "    ]\n"
        "  }\n"
        "}\n"
        "lever {\n"
        "  Interaction: {\n"
        "    states: [\n"
        "      {name: \"up\", send: [{target: gate, state: \"closed\"}]},\n"
        "      {name: \"down\", send: [{target: gate, state: \"open\"}]}\n"
        "    ]\n"
        "  }\n"
        "}\n"
        "bell {\n"
        "  Interaction: {states: [{name: \"a\", send: [{target: gate}]}]}\n"
        "}\n" }) != 0);

    ecs_entity_t gate = ecs_lookup(world, "gate");
    ecs_entity_t lever = ecs_lookup(world, "lever");
    box_interaction_go(world, lever, "down");
    test_int(box_interaction_state(world, gate), 1);
    test_flt(ecs_get(world, gate, Position)->y, 3);
    box_interaction_go(world, lever, "up");
    test_int(box_interaction_state(world, gate), 0);
    test_flt(ecs_get(world, gate, Position)->y, 0);

    box_interaction_go(world, ecs_lookup(world, "bell"), "a");
    test_int(box_interaction_state(world, gate), 1);

    ecs_fini(world);
}

void Interaction_send_cycle_stops(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.interaction\n"
        "a {}\n"
        "b {}\n"
        "a { Interaction: {states: [{name: \"x\"}, "
        "{name: \"y\", send: [{target: b, state: \"y\"}]}]} }\n"
        "b { Interaction: {states: [{name: \"x\"}, "
        "{name: \"y\", send: [{target: a, state: \"y\"}]}]} }\n" }) != 0);

    ecs_entity_t a = ecs_lookup(world, "a");
    ecs_entity_t b = ecs_lookup(world, "b");
    test_bool(box_interaction_go(world, a, "y"), true);
    int32_t total = ecs_get(world, a, InteractionStatus)->entered +
        ecs_get(world, b, InteractionStatus)->entered;
    test_int(total, 9);

    ecs_fini(world);
}

void Interaction_sound_file(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "bell {\n"
        "  Position: {1, 2, 3}\n"
        "  Interaction: {states: [{name: \"ring\", sounds: [{file: \"test/assets/audio/kick.wav\"}]}]}\n"
        "}\n"
        "gong {\n"
        "  Interaction: {states: [{name: \"ring\", sounds: [{file: \"test/assets/audio/kick.wav\"}]}]}\n"
        "}\n" }) != 0);

    ecs_entity_t scope = ecs_lookup(world, "box.interaction.sounds");
    test_assert(scope != 0);
    ecs_iter_t it = ecs_children(world, scope);
    int32_t count = 0;
    ecs_entity_t sound = 0;
    while (ecs_children_next(&it)) {
        count += it.count;
        sound = it.count ? it.entities[0] : sound;
    }
    test_int(count, 1);
    test_str(ecs_get(world, sound, SoundFile)->path, "test/assets/audio/kick.wav");

    ecs_entity_t bell = ecs_lookup(world, "bell");
    test_bool(box_interaction_go(world, bell, "ring"), true);
    test_bool(box_interaction_go(world, bell, "ring"), true);
    test_int(ecs_get(world, bell, InteractionStatus)->entered, 2);

    ecs_fini(world);
}

void Interaction_transition_target(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.transition\n"
        "using box.interaction\n"
        "door {\n"
        "  Rotation: {0, 0, 0}\n"
        "  Transition: [Rotation: {duration: 0.5}]\n"
        "  Interaction: {\n"
        "    states: [\n"
        "      {name: \"closed\", set: [{value: {Rotation: {0, 0, 0}}}]},\n"
        "      {name: \"open\", set: [{value: {Rotation: {0, 1.5, 0}}}]}\n"
        "    ]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t door = ecs_lookup(world, "door");
    ecs_progress(world, 0.1f);
    box_interaction_go(world, door, "open");
    test_flt(ecs_get(world, door, Rotation)->y, 1.5f);
    test_assert(box_transition_get(world, door, ecs_id(Rotation)) != NULL);
    ecs_progress(world, 0.1f);
    test_flt(ecs_get(world, door, Rotation)->y, 1.5f);

    ecs_fini(world);
}

void Interaction_prefab_instances(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "prefab Door {\n"
        "  Position: {0, 0, 0}\n"
        "  leaf { Rotation: {0, 0, 0} }\n"
        "  Interaction: {\n"
        "    states: [\n"
        "      {name: \"closed\", set: [{path: \"leaf\", value: {Rotation: {0, 0, 0}}}]},\n"
        "      {name: \"open\", set: [{path: \"leaf\", value: {Rotation: {0, 1.5, 0}}}]}\n"
        "    ]\n"
        "  }\n"
        "}\n"
        "a : Door { Position: {0, 0, 0} }\n"
        "b : Door { Position: {5, 0, 0} }\n" }) != 0);

    ecs_entity_t prefab = ecs_lookup(world, "Door");
    ecs_entity_t a = ecs_lookup(world, "a");
    ecs_entity_t b = ecs_lookup(world, "b");
    test_assert(!ecs_owns(world, a, Interaction));
    test_assert(ecs_owns(world, a, InteractionStatus));
    test_assert(ecs_owns(world, b, InteractionStatus));

    test_bool(box_interaction_go(world, a, "open"), true);
    ecs_entity_t base_leaf = ecs_lookup(world, "Door.leaf");
    ecs_entity_t a_leaf = 0, b_leaf = 0;
    ecs_iter_t it = ecs_children(world, a);
    while (ecs_children_next(&it)) {
        a_leaf = it.count ? it.entities[0] : a_leaf;
    }
    it = ecs_children(world, b);
    while (ecs_children_next(&it)) {
        b_leaf = it.count ? it.entities[0] : b_leaf;
    }
    test_assert(ecs_has_pair(world, a_leaf, EcsIsA, base_leaf));
    test_assert(ecs_has_pair(world, b_leaf, EcsIsA, base_leaf));
    test_flt(ecs_get(world, a_leaf, Rotation)->y, 1.5f);
    test_flt(ecs_get(world, b_leaf, Rotation)->y, 0);
    test_flt(ecs_get(world, ecs_lookup(world, "Door.leaf"), Rotation)->y, 0);
    test_int(box_interaction_state(world, a), 1);
    test_int(box_interaction_state(world, b), 0);
    test_assert(ecs_get(world, prefab, InteractionStatus)->state == NULL);

    ecs_fini(world);
}

void Interaction_prefab_shared_definition(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "prefab Lamp {\n"
        "  Interaction: {states: [{name: \"off\"}, {name: \"on\"}]}\n"
        "}\n"
        "a : Lamp {}\n" }) != 0);

    ecs_entity_t prefab = ecs_lookup(world, "Lamp");
    ecs_entity_t a = ecs_lookup(world, "a");
    test_bool(box_interaction_go(world, a, NULL), true);
    test_str(ecs_get(world, a, InteractionStatus)->state, "on");

    test_assert(ecs_script(world, { .code =
        "using box.interaction\n"
        "Lamp { Interaction: {states: [{name: \"dim\"}, {name: \"on\"}, {name: \"off\"}]} }\n"
        }) != 0);
    test_int(box_interaction_state(world, a), 1);
    test_bool(box_interaction_go(world, a, NULL), true);
    test_str(ecs_get(world, a, InteractionStatus)->state, "off");
    (void)prefab;

    ecs_fini(world);
}

void Interaction_status_restore(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "door {\n"
        "  Rotation: {0, 0, 0}\n"
        "  Interaction: {\n"
        "    states: [\n"
        "      {name: \"closed\", set: [{value: {Rotation: {0, 0, 0}}}]},\n"
        "      {name: \"open\", set: [{value: {Rotation: {0, 1.5, 0}}}]}\n"
        "    ]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t door = ecs_lookup(world, "door");
    Rotation rot = *ecs_get(world, door, Rotation);
    InteractionStatus *saved = ecs_ptr_new(world, ecs_id(InteractionStatus));
    ecs_ptr_copy(world, ecs_id(InteractionStatus), saved, ecs_get(world, door, InteractionStatus));

    box_interaction_go(world, door, NULL);
    test_int(box_interaction_state(world, door), 1);

    ecs_set_id(world, door, ecs_id(InteractionStatus), sizeof(InteractionStatus), saved);
    ecs_set_ptr(world, door, Rotation, &rot);
    test_int(box_interaction_state(world, door), 0);
    test_flt(ecs_get(world, door, Rotation)->y, 0);

    box_interaction_go(world, door, NULL);
    test_int(box_interaction_state(world, door), 1);
    test_flt(ecs_get(world, door, Rotation)->y, 1.5f);

    ecs_ptr_free(world, ecs_id(InteractionStatus), saved);
    ecs_fini(world);
}

void Interaction_state_function(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.interaction\n"
        "e { Interaction: {initial: \"b\", states: [{name: \"a\"}, {name: \"b\"}]} }\n" }) != 0);

    ecs_entity_t e = ecs_lookup(world, "e");
    char *name = NULL;
    ecs_value_t v = { .type = ecs_id(ecs_string_t), .ptr = &name };
    test_assert(ecs_expr_run(world, "box.interaction.state(e)", &v, NULL) != NULL);
    test_str(name, "b");

    bool ok = false;
    ecs_value_t r = { .type = ecs_id(ecs_bool_t), .ptr = &ok };
    test_assert(ecs_expr_run(world, "box.interaction.go(e, \"a\")", &r, NULL) != NULL);
    test_bool(ok, true);
    test_int(box_interaction_state(world, e), 0);

    test_assert(ecs_expr_run(world, "box.interaction.state(e)", &v, NULL) != NULL);
    test_str(name, "a");

    ecs_os_free(name);
    ecs_fini(world);
}

void Interaction_capture_function(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "gate { Position: {0, 2, 0} }\n"
        "door {\n"
        "  Rotation: {0, 0.5, 0}\n"
        "  Interaction: {\n"
        "    states: [{name: \"closed\"}, {name: \"open\", set: [{value: {Rotation: {0, 1, 0}}}]}]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t door = ecs_lookup(world, "door");
    ecs_entity_t gate = ecs_lookup(world, "gate");
    char *text = NULL;
    ecs_value_t v = { .type = ecs_id(ecs_string_t), .ptr = &text };
    test_assert(ecs_expr_run(world,
        "box.interaction.capture(door, 1, door, box.transform.Rotation)", &v, NULL) != NULL);
    char *code = flecs_asprintf("using box.interaction\ndoor { Interaction: %s }\n", text);
    test_assert(ecs_script(world, { .code = code }) != 0);
    ecs_os_free(code);
    const InteractionState *open = ecs_vec_get_t(
        &ecs_get(world, door, Interaction)->states, InteractionState, 1);
    test_int(ecs_vec_count(&open->set), 1);
    test_flt(((Rotation*)ecs_vec_first_t(&open->set, InteractionSet)->value.ptr)->y, 0.5f);

    test_assert(ecs_expr_run(world,
        "box.interaction.capture(door, 0, gate, box.transform.Position)", &v, NULL) != NULL);
    code = flecs_asprintf("using box.interaction\ndoor { Interaction: %s }\n", text);
    test_assert(ecs_script(world, { .code = code }) != 0);
    ecs_os_free(code);
    const InteractionState *closed = ecs_vec_get_t(
        &ecs_get(world, door, Interaction)->states, InteractionState, 0);
    test_int(ecs_vec_count(&closed->set), 1);
    test_uint(ecs_vec_first_t(&closed->set, InteractionSet)->target, gate);

    ecs_set(world, gate, Position, {0, 0, 0});
    box_interaction_go(world, door, "closed");
    test_flt(ecs_get(world, gate, Position)->y, 2);

    test_assert(ecs_expr_run(world,
        "box.interaction.capture(door, 5, door, box.transform.Rotation)", &v, NULL) != NULL);
    test_str(text, "");

    ecs_os_free(text);
    ecs_fini(world);
}

void Interaction_capture_descendant(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.interaction\n"
        "prefab Bridge {\n"
        "  deck { hinge { Rotation: {0, 0, 0} } }\n"
        "  Interaction: {states: [{name: \"up\"}, {name: \"down\"}]}\n"
        "}\n"
        "bridge : Bridge {}\n" }) != 0);

    ecs_entity_t bridge = ecs_lookup(world, "bridge");
    ecs_entity_t hinge = box_animation_lookup(world, bridge, "deck.hinge");
    test_assert(hinge != 0);
    test_assert(hinge != ecs_lookup(world, "Bridge.deck.hinge"));
    ecs_set(world, hinge, Rotation, {1, 0, 0});

    char *text = NULL;
    ecs_value_t v = { .type = ecs_id(ecs_string_t), .ptr = &text };
    char *expr = flecs_asprintf(
        "box.interaction.capture(bridge, 1, #%llu, box.transform.Rotation)",
        (unsigned long long)hinge);
    test_assert(ecs_expr_run(world, expr, &v, NULL) != NULL);
    test_assert(strstr(text, "path: \"deck.hinge\"") != NULL);
    test_assert(strstr(text, "target: 0") != NULL || strstr(text, "target: #0") != NULL);

    char *code = flecs_asprintf("using box.interaction\nBridge { Interaction: %s }\n", text);
    test_assert(ecs_script(world, { .code = code }) != 0);
    ecs_set(world, hinge, Rotation, {0, 0, 0});
    box_interaction_go(world, bridge, "down");
    test_flt(ecs_get(world, hinge, Rotation)->x, 1);
    test_flt(ecs_get(world, ecs_lookup(world, "Bridge.deck.hinge"), Rotation)->x, 0);

    ecs_os_free(expr);
    ecs_os_free(code);
    ecs_os_free(text);
    ecs_fini(world);
}

void Interaction_append_erase(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.interaction\n"
        "e { Interaction: {states: [{name: \"state2\"}]} }\n" }) != 0);

    ecs_entity_t e = ecs_lookup(world, "e");
    const char *exprs[] = {
        "box.interaction.append(e, \"states\", -1)",
        "box.interaction.append(e, \"enable\", 1)",
        "box.interaction.append(e, \"sounds\", 1)",
        "box.interaction.append(e, \"remove\", 0)",
        "box.interaction.append(e, \"send\", 0)",
        "box.interaction.erase(e, \"states\", -1, 0)"
    };
    char *text = NULL;
    ecs_value_t v = { .type = ecs_id(ecs_string_t), .ptr = &text };
    int32_t i;
    for (i = 0; i < 6; i ++) {
        test_assert(ecs_expr_run(world, exprs[i], &v, NULL) != NULL);
        test_assert(text[0] != '\0');
        char *code = flecs_asprintf("using box.interaction\ne { Interaction: %s }\n", text);
        test_assert(ecs_script(world, { .code = code }) != 0);
        ecs_os_free(code);
        if (i == 0) {
            const Interaction *in = ecs_get(world, e, Interaction);
            test_int(ecs_vec_count(&in->states), 2);
            test_str(ecs_vec_get_t(&in->states, InteractionState, 1)->name, "state3");
        }
    }

    const Interaction *in = ecs_get(world, e, Interaction);
    test_int(ecs_vec_count(&in->states), 1);
    const InteractionState *s = ecs_vec_first_t(&in->states, InteractionState);
    test_str(s->name, "state3");
    test_int(ecs_vec_count(&s->enable), 1);
    test_bool(ecs_vec_first_t(&s->enable, InteractionEnable)->enabled, true);
    test_int(ecs_vec_count(&s->sounds), 1);
    test_flt(ecs_vec_first_t(&s->sounds, InteractionSound)->volume, 1);
    test_int(ecs_vec_count(&s->remove), 0);

    test_assert(ecs_expr_run(world, "box.interaction.erase(e, \"states\", -1, 4)", &v, NULL) != NULL);
    test_str(text, "");
    test_assert(ecs_expr_run(world, "box.interaction.append(e, \"set\", 3)", &v, NULL) != NULL);
    test_str(text, "");
    test_assert(ecs_expr_run(world, "box.interaction.append(e, \"bogus\", 0)", &v, NULL) != NULL);
    test_str(text, "");

    ecs_os_free(text);
    ecs_fini(world);
}

void Interaction_append_state_names(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.interaction\n"
        "e { Interaction: {} }\n" }) != 0);

    ecs_entity_t e = ecs_lookup(world, "e");
    char *text = NULL;
    ecs_value_t v = { .type = ecs_id(ecs_string_t), .ptr = &text };
    int32_t i;
    for (i = 0; i < 2; i ++) {
        test_assert(ecs_expr_run(world, "box.interaction.append(e, \"states\", -1)", &v,
            NULL) != NULL);
        char *code = flecs_asprintf("using box.interaction\ne { Interaction: %s }\n", text);
        test_assert(ecs_script(world, { .code = code }) != 0);
        ecs_os_free(code);
    }

    const Interaction *in = ecs_get(world, e, Interaction);
    test_int(ecs_vec_count(&in->states), 2);
    test_str(ecs_vec_get_t(&in->states, InteractionState, 0)->name, "state1");
    test_str(ecs_vec_get_t(&in->states, InteractionState, 1)->name, "state2");

    ecs_os_free(text);
    ecs_fini(world);
}

void Interaction_recapture_path_member(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.material\n"
        "using box.interaction\n"
        "lantern {\n"
        "  lamp { Emissive: {strength: 3, color: {255, 200, 100}} }\n"
        "  Interaction: {\n"
        "    states: [\n"
        "      {name: \"off\",\n"
        "        set: [{path: \"lamp\", component: Emissive, member: \"strength\"}]},\n"
        "      {name: \"on\", set: [{path: \"lamp\", value: {Emissive: {strength: 1}}}]}\n"
        "    ]\n"
        "  }\n"
        "}\n" }) != 0);

    ecs_entity_t lantern = ecs_lookup(world, "lantern");
    char *text = NULL;
    ecs_value_t v = { .type = ecs_id(ecs_string_t), .ptr = &text };
    test_assert(ecs_expr_run(world, "box.interaction.recapture(lantern, 0, 0)", &v, NULL) != NULL);
    char *code = flecs_asprintf("using box.interaction\nlantern { Interaction: %s }\n", text);
    test_assert(ecs_script(world, { .code = code }) != 0);
    ecs_os_free(code);

    const InteractionSet *off = ecs_vec_first_t(&ecs_vec_get_t(
        &ecs_get(world, lantern, Interaction)->states, InteractionState, 0)->set, InteractionSet);
    test_uint(off->value.type, ecs_id(ecs_f32_t));
    test_flt(*(float*)off->value.ptr, 3);

    test_assert(ecs_expr_run(world, "box.interaction.recapture(lantern, 1, 0)", &v, NULL) != NULL);
    code = flecs_asprintf("using box.interaction\nlantern { Interaction: %s }\n", text);
    test_assert(ecs_script(world, { .code = code }) != 0);
    ecs_os_free(code);

    const InteractionSet *on = ecs_vec_first_t(&ecs_vec_get_t(
        &ecs_get(world, lantern, Interaction)->states, InteractionState, 1)->set, InteractionSet);
    test_uint(on->value.type, ecs_id(Emissive));
    test_flt(((Emissive*)on->value.ptr)->strength, 3);
    test_int(((Emissive*)on->value.ptr)->color.g, 200);

    ecs_os_free(text);
    ecs_fini(world);
}

void Interaction_value_type_function(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.material\n"
        "using box.interaction\n"
        "e {\n"
        "  Interaction: {states: [{name: \"a\", set: [\n"
        "    {component: Emissive, member: \"strength\"},\n"
        "    {component: Emissive, member: \"color\"},\n"
        "    {component: Emissive},\n"
        "    {value: {Rotation: {0, 1, 0}}},\n"
        "    {}\n"
        "  ]}]}\n"
        "}\n" }) != 0);

    const char *exprs[] = {
        "box.interaction.value_type(e, 0, 0)",
        "box.interaction.value_type(e, 0, 1)",
        "box.interaction.value_type(e, 0, 2)",
        "box.interaction.value_type(e, 0, 3)",
        "box.interaction.value_type(e, 0, 4)",
        "box.interaction.value_type(e, 0, 5)",
        "box.interaction.value_type(e, 1, 0)"
    };
    ecs_entity_t expect[] = {
        ecs_id(ecs_f32_t), ecs_id(Rgb), ecs_id(Emissive), ecs_id(Rotation), 0, 0, 0
    };
    int32_t i;
    for (i = 0; i < 7; i ++) {
        ecs_entity_t type = 1;
        ecs_value_t v = { .type = ecs_id(ecs_entity_t), .ptr = &type };
        test_assert(ecs_expr_run(world, exprs[i], &v, NULL) != NULL);
        test_uint(type, expect[i]);
    }

    ecs_fini(world);
}
