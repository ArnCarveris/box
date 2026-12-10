/**
 * @file Play.c
 * @brief Tests for Play sessions, which put back the entities of a scene when they stop.
 */

#include <box.h>
#include <bake_test.h>
#include <string.h>

void Play_stop_puts_back_values(void) {
    // types/play
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *file = box_app_locate("test/assets/play/scene.flecs");
    ecs_entity_t scene = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "scene" }), .filename = file });
    ecs_os_free(file);
    test_assert(scene != 0);
    ecs_entity_t ground = ecs_lookup(world, "ground");
    ecs_entity_t sails = ecs_lookup(world, "windmill.sails");
    test_assert(ground != 0);
    test_assert(sails != 0);

    ecs_singleton_set(world, Play, { .playing = true, .scene = scene });
    for (int i = 0; i < 4; i ++) {
        ecs_progress(world, 0.25f);
    }

    const PlayStatus *status = ecs_get(world, ecs_id(Play), PlayStatus);
    test_assert(status != NULL);
    test_bool(status->playing, true);
    test_int(status->entities, 4);
    test_assert(ecs_get(world, sails, Rotation)->z > 1);
    test_assert(ecs_singleton_get(world, GameTime)->time > 0.5);
    ecs_set(world, ground, Position, {5, 6, 7});

    ecs_singleton_set(world, GameClock, { .paused = true, .scale = 1 });
    ecs_singleton_set(world, Play, { .playing = false, .scene = scene });
    ecs_progress(world, 0.25f);

    status = ecs_get(world, ecs_id(Play), PlayStatus);
    test_bool(status->playing, false);
    test_int(status->changed, 2);
    test_int(status->created, 0);
    test_int(status->deleted, 0);
    test_flt(ecs_get(world, sails, Rotation)->z, 0.5);
    test_flt(ecs_get(world, ground, Position)->x, 0);
    test_flt(ecs_get(world, ground, Position)->y, 0);
    test_flt(ecs_get(world, ground, Position)->z, 0);
    test_flt(ecs_get(world, ground, WorldTransform)->position[0], 0);
    test_flt(ecs_singleton_get(world, GameTime)->time, 0);

    ecs_fini(world);
}

void Play_stop_deletes_entities_play_created(void) {
    // types/play
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *file = box_app_locate("test/assets/play/scene.flecs");
    ecs_entity_t scene = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "scene" }), .filename = file });
    ecs_os_free(file);
    test_assert(scene != 0);

    ecs_singleton_set(world, Play, { .playing = true, .scene = scene });
    ecs_progress(world, 0.25f);

    ecs_entity_t spark = ecs_entity(world, { .name = "spark" });
    ecs_add_pair(world, spark, ecs_id(EcsScript), scene);
    ecs_set(world, spark, Position, {1, 1, 1});
    ecs_entity_t other = ecs_entity(world, { .name = "other" });
    ecs_set(world, other, Position, {2, 2, 2});
    ecs_progress(world, 0.25f);

    ecs_singleton_set(world, Play, { .playing = false, .scene = scene });
    ecs_progress(world, 0.25f);

    const PlayStatus *status = ecs_get(world, ecs_id(Play), PlayStatus);
    test_int(status->deleted, 1);
    test_int(status->created, 0);
    test_assert(!ecs_is_alive(world, spark));
    test_assert(ecs_is_alive(world, other));
    test_flt(ecs_get(world, other, Position)->x, 2);

    ecs_fini(world);
}

void Play_stop_makes_deleted_entities_again(void) {
    // types/play
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *file = box_app_locate("test/assets/play/scene.flecs");
    ecs_entity_t scene = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "scene" }), .filename = file });
    ecs_os_free(file);
    test_assert(scene != 0);
    ecs_entity_t windmill = ecs_lookup(world, "windmill");
    ecs_entity_t sails = ecs_lookup(world, "windmill.sails");
    ecs_entity_t crate = ecs_lookup(world, "crate");
    test_assert(crate != 0);

    ecs_singleton_set(world, Play, { .playing = true, .scene = scene });
    ecs_progress(world, 0.25f);
    ecs_delete(world, windmill);
    ecs_delete(world, crate);
    test_assert(!ecs_is_alive(world, sails));
    ecs_progress(world, 0.25f);

    ecs_singleton_set(world, GameClock, { .paused = true, .scale = 1 });
    ecs_singleton_set(world, Play, { .playing = false, .scene = scene });
    ecs_progress(world, 0.25f);

    const PlayStatus *status = ecs_get(world, ecs_id(Play), PlayStatus);
    test_int(status->created, 3);
    test_int(status->deleted, 0);
    test_assert(ecs_is_alive(world, windmill));
    test_assert(ecs_is_alive(world, sails));
    test_assert(ecs_is_alive(world, crate));
    test_assert(ecs_lookup(world, "windmill") == windmill);
    test_assert(ecs_lookup(world, "windmill.sails") == sails);
    test_assert(ecs_lookup(world, "crate") == crate);
    test_assert(ecs_get_parent(world, sails) == windmill);
    test_assert(ecs_has_pair(world, sails, ecs_id(EcsScript), scene));
    test_flt(ecs_get(world, windmill, Position)->y, 2);
    test_flt(ecs_get(world, sails, Rotation)->z, 0.5);
    test_flt(ecs_get(world, sails, AngularVelocity)->z, 2);
    test_flt(ecs_get(world, crate, Position)->x, 4);

    ecs_progress(world, 0.25f);
    test_flt(ecs_get(world, sails, WorldTransform)->position[1], 2);

    ecs_fini(world);
}

void Play_stop_points_at_entities_made_with_new_id(void) {
    // types/play
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ECS_TAG(world, Likes);
    ecs_entity_t target = ecs_struct(world, {
        .entity = ecs_entity(world, { .name = "Target" }),
        .members = {{ .name = "entity", .type = ecs_id(ecs_entity_t) }}
    });
    char *file = box_app_locate("test/assets/play/scene.flecs");
    ecs_entity_t scene = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "scene" }), .filename = file });
    ecs_os_free(file);
    test_assert(scene != 0);
    ecs_entity_t windmill = ecs_lookup(world, "windmill");
    ecs_entity_t sails = ecs_lookup(world, "windmill.sails");
    ecs_entity_t watcher = ecs_entity(world, { .name = "watcher" });
    ecs_add_pair(world, watcher, ecs_id(EcsScript), scene);
    ecs_set_id(world, watcher, target, sizeof(ecs_entity_t), &windmill);
    ecs_add_pair(world, watcher, Likes, windmill);

    ecs_singleton_set(world, Play, { .playing = true, .scene = scene });
    ecs_progress(world, 0.25f);
    ecs_delete(world, windmill);
    ecs_entity_t taker = ecs_new(world);
    test_assert((uint32_t)taker == (uint32_t)windmill || (uint32_t)taker == (uint32_t)sails);
    ecs_entity_t taker_2 = ecs_new(world);
    test_assert(taker_2 != 0);
    ecs_progress(world, 0.25f);

    ecs_singleton_set(world, GameClock, { .paused = true, .scale = 1 });
    ecs_singleton_set(world, Play, { .playing = false, .scene = scene });
    ecs_progress(world, 0.25f);

    ecs_entity_t made = ecs_lookup(world, "windmill");
    test_assert(made != 0);
    test_assert(made != windmill);
    test_assert(ecs_is_alive(world, taker));
    test_assert(ecs_get_parent(world, ecs_lookup(world, "windmill.sails")) == made);
    test_assert(*(const ecs_entity_t*)ecs_get_id(world, watcher, target) == made);
    test_assert(ecs_has_pair(world, watcher, Likes, made));
    test_flt(ecs_get(world, made, Position)->y, 2);
    test_int(ecs_get(world, ecs_id(Play), PlayStatus)->created, 2);

    ecs_fini(world);
}

void Play_stop_puts_back_components_and_tags(void) {
    // types/play
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ECS_TAG(world, Marked);
    char *file = box_app_locate("test/assets/play/scene.flecs");
    ecs_entity_t scene = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "scene" }), .filename = file });
    ecs_os_free(file);
    test_assert(scene != 0);
    ecs_entity_t ground = ecs_lookup(world, "ground");
    ecs_entity_t sails = ecs_lookup(world, "windmill.sails");

    ecs_singleton_set(world, Play, { .playing = true, .scene = scene });
    ecs_progress(world, 0.25f);
    ecs_set(world, ground, Velocity, {0, 1, 0});
    ecs_add(world, ground, Marked);
    ecs_remove(world, ground, Box);
    ecs_remove(world, sails, AngularVelocity);
    ecs_progress(world, 0.25f);

    ecs_singleton_set(world, GameClock, { .paused = true, .scale = 1 });
    ecs_singleton_set(world, Play, { .playing = false, .scene = scene });
    ecs_progress(world, 0.25f);

    test_assert(!ecs_has(world, ground, Velocity));
    test_assert(!ecs_has(world, ground, Marked));
    test_assert(ecs_has(world, ground, Box));
    test_flt(ecs_get(world, ground, Box)->x, 10);
    test_flt(ecs_get(world, ground, Position)->y, 0);
    test_assert(ecs_has(world, sails, AngularVelocity));
    test_flt(ecs_get(world, sails, AngularVelocity)->z, 2);
    test_flt(ecs_get(world, sails, Rotation)->z, 0.5);
    test_int(ecs_get(world, ecs_id(Play), PlayStatus)->changed, 2);

    ecs_fini(world);
}

void Play_stop_puts_back_game_state(void) {
    // types/play
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t measured = ecs_struct(world, {
        .entity = ecs_entity(world, { .name = "Measured" }),
        .members = {{ .name = "value", .type = ecs_id(ecs_i32_t) }}
    });
    ecs_add_id(world, measured, RuntimeState);
    ecs_entity_t machine = ecs_struct(world, {
        .entity = ecs_entity(world, { .name = "Machine" }),
        .members = {{ .name = "value", .type = ecs_id(ecs_i32_t) }}
    });
    ecs_add_id(world, machine, RuntimeState);
    ecs_add_id(world, machine, GameState);
    char *file = box_app_locate("test/assets/play/scene.flecs");
    ecs_entity_t scene = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "scene" }), .filename = file });
    ecs_os_free(file);
    test_assert(scene != 0);
    ecs_entity_t ground = ecs_lookup(world, "ground");
    int32_t one = 1, two = 2;
    ecs_set_id(world, ground, measured, sizeof(int32_t), &one);
    ecs_set_id(world, ground, machine, sizeof(int32_t), &one);

    ecs_singleton_set(world, Play, { .playing = true, .scene = scene });
    ecs_progress(world, 0.25f);
    ecs_set_id(world, ground, measured, sizeof(int32_t), &two);
    ecs_set_id(world, ground, machine, sizeof(int32_t), &two);

    ecs_singleton_set(world, Play, { .playing = false, .scene = scene });
    ecs_progress(world, 0.25f);

    test_int(*(const int32_t*)ecs_get_id(world, ground, measured), 2);
    test_int(*(const int32_t*)ecs_get_id(world, ground, machine), 1);
    test_assert(ecs_has_id(world, ecs_id(InteractionStatus), GameState));

    ecs_fini(world);
}

void Play_stop_puts_back_parent_and_name(void) {
    // types/play
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *file = box_app_locate("test/assets/play/scene.flecs");
    ecs_entity_t scene = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "scene" }), .filename = file });
    ecs_os_free(file);
    test_assert(scene != 0);
    ecs_entity_t ground = ecs_lookup(world, "ground");
    ecs_entity_t windmill = ecs_lookup(world, "windmill");
    ecs_entity_t sails = ecs_lookup(world, "windmill.sails");
    ecs_entity_t crate = ecs_lookup(world, "crate");

    ecs_singleton_set(world, Play, { .playing = true, .scene = scene });
    ecs_progress(world, 0.25f);
    ecs_add_pair(world, crate, EcsChildOf, ground);
    ecs_set_name(world, sails, "blades");
    ecs_progress(world, 0.25f);

    ecs_singleton_set(world, Play, { .playing = false, .scene = scene });
    ecs_progress(world, 0.25f);

    test_assert(ecs_get_parent(world, crate) == 0);
    test_assert(ecs_lookup(world, "crate") == crate);
    test_str(ecs_get_name(world, sails), "sails");
    test_assert(ecs_get_parent(world, sails) == windmill);
    test_assert(ecs_lookup(world, "windmill.sails") == sails);

    ecs_fini(world);
}

void Play_play_again_after_stop(void) {
    // types/play
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *file = box_app_locate("test/assets/play/scene.flecs");
    ecs_entity_t scene = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "scene" }), .filename = file });
    ecs_os_free(file);
    test_assert(scene != 0);
    ecs_entity_t sails = ecs_lookup(world, "windmill.sails");
    ecs_entity_t crate = ecs_lookup(world, "crate");

    for (int i = 0; i < 3; i ++) {
        ecs_singleton_set(world, GameClock, { .paused = false, .scale = 1 });
        ecs_singleton_set(world, Play, { .playing = true, .scene = scene });
        ecs_progress(world, 0.25f);
        ecs_progress(world, 0.25f);
        test_flt(ecs_get(world, sails, Rotation)->z, 1.5);
        ecs_delete(world, crate);

        ecs_singleton_set(world, GameClock, { .paused = true, .scale = 1 });
        ecs_singleton_set(world, Play, { .playing = false, .scene = scene });
        ecs_progress(world, 0.25f);
        test_assert(ecs_is_alive(world, crate));
        test_flt(ecs_get(world, crate, Position)->x, 4);
        test_flt(ecs_get(world, sails, Rotation)->z, 0.5);
    }

    test_int(ecs_get(world, ecs_id(Play), PlayStatus)->created, 1);

    ecs_fini(world);
}

void Play_scene_deleted_ends_session(void) {
    // types/play
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *file = box_app_locate("test/assets/play/scene.flecs");
    ecs_entity_t scene = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "scene" }), .filename = file });
    ecs_os_free(file);
    test_assert(scene != 0);

    ecs_singleton_set(world, Play, { .playing = true, .scene = scene });
    ecs_progress(world, 0.25f);
    test_bool(ecs_get(world, ecs_id(Play), PlayStatus)->playing, true);

    ecs_delete(world, scene);
    test_bool(ecs_get(world, ecs_id(Play), PlayStatus)->playing, false);
    ecs_progress(world, 0.25f);
    test_bool(ecs_get(world, ecs_id(Play), PlayStatus)->playing, false);
    test_int(ecs_get(world, ecs_id(Play), PlayStatus)->changed, 0);

    ecs_fini(world);
}

void Play_fini_while_playing(void) {
    // types/play
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *file = box_app_locate("test/assets/play/scene.flecs");
    ecs_entity_t scene = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "scene" }), .filename = file });
    ecs_os_free(file);
    test_assert(scene != 0);

    ecs_singleton_set(world, Play, { .playing = true, .scene = scene });
    ecs_progress(world, 0.25f);
    ecs_delete(world, ecs_lookup(world, "windmill"));
    ecs_progress(world, 0.25f);
    test_bool(ecs_get(world, ecs_id(Play), PlayStatus)->playing, true);

    ecs_fini(world);
}

void Play_engine_state_is_runtime_state(void) {
    // types/play
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_has_id(world, ecs_id(WorldTransform), RuntimeState));
    test_assert(ecs_has_id(world, ecs_id(PlayStatus), RuntimeState));
    test_assert(ecs_has_id(world, ecs_id(AppStatus), RuntimeState));
    test_assert(!ecs_has_id(world, ecs_id(Position), RuntimeState));
    test_assert(!ecs_has_id(world, ecs_id(Play), RuntimeState));

    ecs_fini(world);
}
