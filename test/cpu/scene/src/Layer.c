/**
 * @file Layer.c
 * @brief Tests for the followers of layers (LayerFollow): the camera of a scaled layer stands at
 * the camera of the near layer divided by the scale with its rotation and lens, a proxy also
 * shrinks by the scale, all in the frame the source moved, far from the origin in f64.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>

/** Scale of the layers of the tests, 1:6000 */
#define LAYER_SCALE (6000.0)

/** Create a world with the source camera far from the origin, turned and pitched.
 *
 * @param out Receives the source camera
 * @return The world
 */
static ecs_world_t* layer_world(
    ecs_entity_t *out)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t source = ecs_new(world);
    ecs_set(world, source, Position, {6e9, 12, -3e9});
    ecs_set(world, source, Rotation, {0.25f, 1.0f, 0});
    ecs_set(world, source, Camera, {.fov = 40, .near_ = 0.1f, .far_ = 1000,
        .aspect_ratio = 2});
    ecs_add(world, source, DynamicTransform);
    *out = source;

    return world;
}

/** Create a follower of a source in a scene of its own.
 *
 * @param world The world
 * @param source The source
 * @param camera Whether the follower is a camera
 * @return The follower
 */
static ecs_entity_t layer_follower(
    ecs_world_t *world,
    ecs_entity_t source,
    bool camera)
{
    ecs_entity_t scene = ecs_new(world);
    ecs_set(world, scene, Scene, {0});

    ecs_entity_t result = ecs_new_w_pair(world, EcsChildOf, scene);
    if (camera) {
        ecs_set(world, result, Camera, {.fov = 90, .near_ = 0.001f, .far_ = 100});
    }

    ecs_set(world, result, LayerFollow, {.source = source, .scale = LAYER_SCALE});

    return result;
}

/** Test that a basis is the basis of another times a factor.
 *
 * @param basis The basis
 * @param expect The other basis
 * @param factor The factor
 */
static void layer_basis_test(
    const mat3 basis,
    const mat3 expect,
    float factor)
{
    int32_t i, j;
    for (i = 0; i < 3; i ++) {
        for (j = 0; j < 3; j ++) {
            test_assert(fabsf(basis[i][j] - expect[i][j] * factor) < 1e-6f);
        }
    }
}

void Layer_camera_divides_position(void) {
    ecs_entity_t source;
    ecs_world_t *world = layer_world(&source);
    ecs_entity_t camera = layer_follower(world, source, true);
    ecs_progress(world, 0);

    test_assert(ecs_has_id(world, camera, ManualTransform));
    const WorldTransform *t = ecs_get(world, camera, WorldTransform);
    test_assert(t != NULL);
    test_assert(fabs(t->position[0] - 1e6) < 1e-6);
    test_assert(fabs(t->position[1] - 0.002) < 1e-9);
    test_assert(fabs(t->position[2] + 5e5) < 1e-6);

    ecs_fini(world);
}

void Layer_camera_keeps_rotation_and_lens(void) {
    ecs_entity_t source;
    ecs_world_t *world = layer_world(&source);
    ecs_entity_t camera = layer_follower(world, source, true);
    ecs_progress(world, 0);

    const WorldTransform *from = ecs_get(world, source, WorldTransform);
    const WorldTransform *t = ecs_get(world, camera, WorldTransform);
    layer_basis_test(t->basis, from->basis, 1.0f);

    const Camera *lens = ecs_get(world, camera, Camera);
    test_flt(lens->fov, 40);
    test_flt(lens->aspect_ratio, 2);
    test_flt(lens->near_, 0.001f);
    test_flt(lens->far_, 100);

    ecs_fini(world);
}

void Layer_proxy_shrinks(void) {
    ecs_entity_t source;
    ecs_world_t *world = layer_world(&source);
    ecs_set(world, source, Scale, {2, 2, 2});
    ecs_entity_t proxy = layer_follower(world, source, false);
    ecs_progress(world, 0);

    const WorldTransform *from = ecs_get(world, source, WorldTransform);
    const WorldTransform *t = ecs_get(world, proxy, WorldTransform);
    layer_basis_test(t->basis, from->basis, (float)(1.0 / LAYER_SCALE));
    test_assert(fabs(t->position[0] - 1e6) < 1e-6);

    ecs_fini(world);
}

void Layer_children_follow_same_frame(void) {
    ecs_entity_t source;
    ecs_world_t *world = layer_world(&source);
    ecs_set(world, source, Rotation, {0, 0, 0});
    ecs_entity_t proxy = layer_follower(world, source, false);
    ecs_entity_t part = ecs_new_w_pair(world, EcsChildOf, proxy);
    ecs_set(world, part, Position, {600, 0, 0});
    ecs_progress(world, 0);

    ecs_set(world, source, Position, {6e9 + 6000, 12, -3e9});
    ecs_progress(world, 0);

    WorldTransform buf;
    const WorldTransform *t = box_transform_world(world, part, &buf);
    test_assert(t != NULL);
    test_assert(fabs(t->position[0] - (1e6 + 1 + 0.1)) < 1e-6);
    test_assert(fabs(t->position[2] + 5e5) < 1e-6);

    ecs_fini(world);
}

void Layer_no_source_stays(void) {
    ecs_entity_t source;
    ecs_world_t *world = layer_world(&source);
    ecs_entity_t proxy = layer_follower(world, source, false);
    ecs_progress(world, 0);
    WorldTransform was = *ecs_get(world, proxy, WorldTransform);

    ecs_set(world, proxy, LayerFollow, {.source = source, .scale = 0});
    ecs_set(world, source, Position, {0, 0, 0});
    ecs_progress(world, 0);
    test_assert(!memcmp(ecs_get(world, proxy, WorldTransform), &was, sizeof(was)));

    ecs_delete(world, source);
    ecs_set(world, proxy, LayerFollow, {.source = source, .scale = LAYER_SCALE});
    ecs_progress(world, 0);
    test_assert(!memcmp(ecs_get(world, proxy, WorldTransform), &was, sizeof(was)));

    ecs_fini(world);
}
