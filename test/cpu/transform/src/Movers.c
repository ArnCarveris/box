/**
 * @file Movers.c
 * @brief The mover registry: indices, the moved list and the quarantine of freed indices.
 */

#include <box.h>
#include <bake_test.h>

void Movers_ref_unref(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxTransform);
    box_transform_movers_t *movers = box_transform_movers(world);

    ecs_entity_t a = ecs_new_w_id(world, DynamicTransform);
    ecs_set(world, a, Position, {1, 2, 3});
    ecs_entity_t b = ecs_new_w_id(world, DynamicTransform);
    ecs_set(world, b, Position, {4, 5, 6});
    ecs_progress(world, 0);

    test_uint(box_transform_mover_ref(world, movers, 0), 0);
    uint32_t ia = box_transform_mover_ref(world, movers, a);
    test_assert(ia != 0);
    test_uint(box_transform_mover_ref(world, movers, a), ia);
    uint32_t ib = box_transform_mover_ref(world, movers, b);
    test_assert(ib != 0 && ib != ia);
    test_uint(box_transform_mover_find(movers, a), ia);
    test_uint(box_transform_mover_entity(movers, ia), a);
    test_flt(box_transform_mover_pose(movers, ia)->position[0], 1);
    test_flt(box_transform_mover_pose(movers, ib)->position[2], 6);
    test_flt(box_transform_mover_pose(movers, 0)->basis[1][1], 1);

    box_transform_mover_unref(movers, ia);
    test_uint(box_transform_mover_entity(movers, ia), a);
    box_transform_mover_unref(movers, ia);
    test_uint(box_transform_mover_entity(movers, ia), 0);
    test_uint(box_transform_mover_find(movers, a), 0);
    test_uint(box_transform_mover_ref(world, movers, a), ia);

    ecs_fini(world);
}

void Movers_moved_dynamic(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxTransform);
    box_transform_movers_t *movers = box_transform_movers(world);
    int32_t watcher = box_transform_movers_watch(movers), count;

    ecs_entity_t a = ecs_new_w_id(world, DynamicTransform);
    ecs_set(world, a, Position, {1, 0, 0});
    ecs_entity_t b = ecs_new_w_id(world, DynamicTransform);
    ecs_set(world, b, Position, {2, 0, 0});
    ecs_progress(world, 0);
    uint32_t ia = box_transform_mover_ref(world, movers, a);
    box_transform_mover_ref(world, movers, b);
    box_transform_movers_moved(movers, watcher, &count);

    ecs_progress(world, 0);
    box_transform_movers_moved(movers, watcher, &count);
    test_int(count, 0);

    ecs_set(world, a, Position, {7, 0, 0});
    ecs_progress(world, 0);
    const uint32_t *moved = box_transform_movers_moved(movers, watcher, &count);
    test_int(count, 1);
    test_uint(moved[0], ia);
    test_flt(box_transform_mover_pose(movers, ia)->position[0], 7);

    ecs_progress(world, 0);
    box_transform_movers_moved(movers, watcher, &count);
    test_int(count, 0);

    ecs_fini(world);
}

void Movers_moved_manual(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxTransform);
    box_transform_movers_t *movers = box_transform_movers(world);
    int32_t watcher = box_transform_movers_watch(movers), count;

    ecs_entity_t a = ecs_new_w_id(world, DynamicTransform);
    ecs_add_id(world, a, ManualTransform);
    ecs_set(world, a, WorldTransform, {.basis = GLM_MAT3_IDENTITY_INIT});
    ecs_progress(world, 0);
    uint32_t ia = box_transform_mover_ref(world, movers, a);

    WorldTransform t = {.basis = GLM_MAT3_IDENTITY_INIT, .position = {0, 3, 0}};
    ecs_set_ptr(world, a, WorldTransform, &t);
    const uint32_t *moved = box_transform_movers_moved(movers, watcher, &count);
    test_int(count, 1);
    test_uint(moved[0], ia);
    test_flt(box_transform_mover_pose(movers, ia)->position[1], 3);

    ecs_fini(world);
}

void Movers_moved_without_position(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxTransform);
    box_transform_movers_t *movers = box_transform_movers(world);
    int32_t watcher = box_transform_movers_watch(movers), count;

    ecs_entity_t parent = ecs_new(world);
    ecs_set(world, parent, Position, {1, 0, 0});
    ecs_entity_t child = ecs_new_w_pair(world, EcsChildOf, parent);
    ecs_add_id(world, child, DynamicTransform);
    ecs_progress(world, 0);
    uint32_t index = box_transform_mover_ref(world, movers, child);
    test_flt(box_transform_mover_pose(movers, index)->position[0], 1);

    ecs_progress(world, 0);
    box_transform_movers_moved(movers, watcher, &count);
    test_int(count, 0);

    ecs_set(world, parent, Position, {5, 0, 0});
    ecs_progress(world, 0);
    const uint32_t *moved = box_transform_movers_moved(movers, watcher, &count);
    test_int(count, 1);
    test_uint(moved[0], index);
    test_flt(box_transform_mover_pose(movers, index)->position[0], 5);

    ecs_fini(world);
}

void Movers_quarantine(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxTransform);
    box_transform_movers_t *movers = box_transform_movers(world);

    ecs_entity_t a = ecs_new_w_id(world, DynamicTransform);
    ecs_entity_t b = ecs_new_w_id(world, DynamicTransform);
    box_transform_movers_fence(movers, 3, 1);
    uint32_t ia = box_transform_mover_ref(world, movers, a);
    box_transform_mover_unref(movers, ia);
    uint32_t ib = box_transform_mover_ref(world, movers, b);
    test_assert(ib != ia);
    box_transform_mover_unref(movers, ib);

    box_transform_movers_fence(movers, 4, 2);
    test_assert(box_transform_mover_ref(world, movers, a) != ia);

    box_transform_movers_fence(movers, 4, 3);
    uint32_t again = box_transform_mover_ref(world, movers, b);
    test_assert(again == ia || again == ib);

    ecs_fini(world);
}
