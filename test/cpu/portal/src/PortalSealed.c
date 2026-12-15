/**
 * @file PortalSealed.c
 * @brief A view whose portals are frozen from a camera that saw no outdoors is sealed: it draws
 * no sky, clouds, stars, background or grass, in the rooms of test/assets/portal/rooms.flecs.
 */

#include "portal_test.h"
#include "render.h"
#include "render_test.h"
#include "portal_marks.h"
#include <box_render_null.h>

/** Create the world of the rooms with the null backend.
 *
 * @param null Receives the backend
 * @return The world
 */
static ecs_world_t* sealed_world(
    box_render_null_t **null)
{
    ecs_world_t *world = portal_test_world();
    *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(*null);
    box_render_set_backend(world, &backend);

    return world;
}

/** Create a view that culls by portals, its camera at an eye and yaw.
 *
 * @param world The world
 * @param x X of the eye
 * @param z Z of the eye
 * @param yaw Yaw of the camera, one of PORTAL_TEST_SOUTH, _NORTH, _EAST and _WEST
 * @param frozen Whether its portals are frozen
 * @return The view
 */
static ecs_entity_t sealed_view(
    ecs_world_t *world,
    float x,
    float z,
    float yaw,
    bool frozen)
{
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, { x, 1.5f, z });
    ecs_set(world, camera, Rotation, { 0, yaw, 0 });
    ecs_set(world, camera, Camera, { .fov = 60, .near_ = 0.1f, .far_ = 500 });

    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera,
        .culling = { .enabled = true, .portals = true, .freeze_portals = frozen }
    });

    return view;
}

/** Run a frame and get a view in the packet the backend received.
 *
 * @param world The world
 * @param null The backend
 * @param view The view entity
 * @return The view of the packet
 */
static const box_render_view_t* sealed_frame(
    ecs_world_t *world,
    box_render_null_t *null,
    ecs_entity_t view)
{
    const box_render_view_t *result = NULL;
    ecs_progress(world, 0.1f);
    box_render_sync(world);
    for (int32_t i = 0; i < ecs_vec_count(&null->last.views); i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&null->last.views, box_render_view_t, i);
        if (v->view == view) {
            result = v;
        }
    }

    test_assert(result != NULL);

    return result;
}

void PortalSealed_frozen_closed_room(void) {
    box_render_null_t *null;
    ecs_world_t *world = sealed_world(&null);
    ecs_entity_t view = sealed_view(world, 20, 5, PORTAL_TEST_WEST, true);

    /* Frozen in the vault behind its closed door: no outdoors, nor once the camera looks out of
     * the entry, as the portals stay as they froze */
    const box_render_view_t *v = sealed_frame(world, null, view);
    test_bool(v->sealed, true);
    test_bool(box_render_portal_outdoors(v), false);

    ecs_entity_t camera = ecs_get(world, view, View)->camera;
    ecs_set(world, camera, Position, { 0, 1.5f, 5 });
    ecs_set(world, camera, Rotation, { 0, PORTAL_TEST_SOUTH, 0 });
    v = sealed_frame(world, null, view);
    test_bool(v->sealed, true);
    test_bool(box_render_portal_outdoors(v), false);

    ecs_fini(world);
    box_render_null_free(null);
}

void PortalSealed_frozen_through_entry(void) {
    box_render_null_t *null;
    ecs_world_t *world = sealed_world(&null);
    ecs_entity_t view = sealed_view(world, 0, 5, PORTAL_TEST_SOUTH, true);

    /* Frozen in the hall looking out of its entry: the outdoors was seen */
    const box_render_view_t *v = sealed_frame(world, null, view);
    test_bool(v->sealed, false);
    test_bool(box_render_portal_outdoors(v), true);

    ecs_fini(world);
    box_render_null_free(null);
}

void PortalSealed_live_closed_room(void) {
    box_render_null_t *null;
    ecs_world_t *world = sealed_world(&null);
    ecs_entity_t view = sealed_view(world, 20, 5, PORTAL_TEST_WEST, false);

    /* A view that does not freeze is never sealed: its own portal regions say what it sees */
    const box_render_view_t *v = sealed_frame(world, null, view);
    test_bool(v->sealed, false);

    ecs_fini(world);
    box_render_null_free(null);
}
