#include <box.h>
#include <bake_test.h>

/** Load test/assets/scenes/shared_children_templates.flecs into a new world.
 *
 * @return The world
 */
static ecs_world_t* script_template_world(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    char *path = box_app_locate("test/assets/scenes/shared_children_templates.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_progress(world, 0);

    return world;
}

/** Look up an entity of the scene and check that it exists.
 *
 * @param world The world
 * @param path Path of the entity
 * @return The entity
 */
static ecs_entity_t script_template_lookup(
    ecs_world_t *world,
    const char *path)
{
    ecs_entity_t e = ecs_lookup(world, path);
    test_assert(e != 0);

    return e;
}

void ScriptTemplate_shared_children_instantiated(void) {
    ecs_world_t *world = script_template_world();
    ecs_entity_t room = ecs_lookup(world, "Room");

    test_assert(room != 0);
    test_assert(ecs_has_id(world, script_template_lookup(world, "street.house_a.room_0"), room));
    test_assert(ecs_has_id(world, script_template_lookup(world, "street.house_a.room_1"), room));
    test_assert(ecs_has_id(world, script_template_lookup(world, "street.house_b.room_0"), room));
    test_assert(ecs_has_id(world, script_template_lookup(world, "street.house_b.room_1"), room));
    script_template_lookup(world, "street.house_a.room_0.chair");
    script_template_lookup(world, "street.house_b.room_1.table");

    ecs_fini(world);
}

void ScriptTemplate_delete_instance_with_shared_children(void) {
    ecs_world_t *world = script_template_world();
    ecs_entity_t a = script_template_lookup(world, "street.house_a");
    ecs_entity_t b = script_template_lookup(world, "street.house_b");

    ecs_delete(world, a);
    ecs_delete(world, b);
    test_assert(!ecs_is_alive(world, a));
    test_assert(!ecs_is_alive(world, b));
    test_assert(ecs_lookup(world, "street.house_a.room_0") == 0);
    test_assert(ecs_lookup(world, "street.house_b.room_1") == 0);

    ecs_fini(world);
}

void ScriptTemplate_delete_parent_with_shared_children(void) {
    ecs_world_t *world = script_template_world();
    ecs_entity_t street = script_template_lookup(world, "street");

    ecs_delete(world, street);
    test_assert(!ecs_is_alive(world, street));
    test_assert(ecs_lookup(world, "street.house_a") == 0);
    test_assert(ecs_lookup(world, "street.house_b") == 0);

    ecs_fini(world);
}

void ScriptTemplate_fini_with_shared_children(void) {
    ecs_world_t *world = script_template_world();

    ecs_fini(world);
    test_assert(true);
}
