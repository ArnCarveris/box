/**
 * @file RuntimeState.c
 * @brief Tests that the components the engine writes and applications only read are marked
 * RuntimeState, and the components applications author are not.
 */

#include <box.h>
#include <bake_test.h>

void RuntimeState_resolves_by_path(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(RuntimeState != 0);
    test_uint(ecs_lookup(world, "box.types.RuntimeState"), RuntimeState);

    ecs_fini(world);
}

void RuntimeState_engine_written_components(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_has_id(world, ecs_id(LoadStatus), RuntimeState));
    test_assert(ecs_has_id(world, ecs_id(EnvironmentStatus), RuntimeState));
    test_assert(ecs_has_id(world, ecs_id(TextureStatus), RuntimeState));
    test_assert(ecs_has_id(world, ecs_id(FontStatus), RuntimeState));
    test_assert(ecs_has_id(world, ecs_id(Texture), RuntimeState));
    test_assert(ecs_has_id(world, ecs_id(FocusStatus), RuntimeState));
    test_assert(ecs_has_id(world, ecs_id(SurfaceStatus), RuntimeState));
    test_assert(ecs_has_id(world, ecs_id(GameTime), RuntimeState));
    test_assert(ecs_has_id(world, ecs_id(AppStatus), RuntimeState));
    test_assert(ecs_has_id(world, ecs_id(LayoutBounds), RuntimeState));
    test_assert(ecs_has_id(world, ecs_id(TextBounds), RuntimeState));
    test_assert(ecs_has_id(world, ecs_id(MeshGraphStatus), RuntimeState));
    test_assert(ecs_has_id(world, ecs_id(IntrinsicBounds), RuntimeState));
    test_assert(ecs_has_id(world, ecs_id(ResolvedBounds), RuntimeState));
    test_assert(ecs_has_id(world, ecs_id(ResolvedBox), RuntimeState));

    ecs_entity_t texture_status = ecs_lookup(world, "box.texture.Status");
    test_uint(texture_status, ecs_id(TextureStatus));
    test_assert(ecs_has_id(world, texture_status, RuntimeState));

    ecs_fini(world);
}

void RuntimeState_user_authored_components(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(!ecs_has_id(world, ecs_id(Environment), RuntimeState));
    test_assert(!ecs_has_id(world, ecs_id(Position), RuntimeState));
    test_assert(!ecs_has_id(world, ecs_id(GameClock), RuntimeState));
    test_assert(!ecs_has_id(world, ecs_id(TexturePath), RuntimeState));
    test_assert(!ecs_has_id(world, ecs_id(Surface), RuntimeState));
    test_assert(!ecs_has_id(world, ecs_id(ViewFreeze), RuntimeState));

    ecs_fini(world);
}
