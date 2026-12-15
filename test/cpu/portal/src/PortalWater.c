/**
 * @file PortalWater.c
 * @brief Where a view lets its water draw, in the rooms of test/assets/portal/rooms.flecs: the
 * regions its stencil marks wet or dry, the plane that clips the water when the eye stands in
 * the entry between the hall and the outdoors, and the copy of both in a capture of its camera.
 *
 * The entry is the opening at z 0 in the south wall of the hall: the outdoors is at z < 0.
 */

#include "portal_test.h"
#include "render.h"
#include "captures.h"
#include "render_test.h"
#include "portal_marks.h"
#include <box_render_null.h>

/** An eye that stands in the entry, a little inside the hall */
#define WATER_TEST_ENTRY_Z (0.2f)

/** Mark the portal regions of an eye, as the extract does for a view.
 *
 * @param world The world
 * @param vis Receives what the eye sees, initialized by the caller
 * @param packet Receives the marks, initialized by the caller
 * @param view Receives the regions and the water clip
 * @param x X of the eye
 * @param z Z of the eye
 * @param yaw Yaw of the camera
 */
static void water_test_marks(
    ecs_world_t *world,
    box_portal_vis_t *vis,
    box_render_packet_t *packet,
    box_render_view_t *view,
    float x,
    float z,
    float yaw)
{
    vec3 eye = { x, 1.5f, z };

    portal_test_traverse(world, vis, x, 1.5f, z, yaw);
    box_render_portal_marks(box_portal_index(world), vis, eye, packet, view);
}

/** Get the side of the water clip of a view a point is on.
 *
 * @param clip The water clip
 * @param x X of the point
 * @param y Y of the point
 * @param z Z of the point
 * @return Positive or zero where the water draws, negative where it is clipped
 */
static float water_test_side(
    const float *clip,
    float x,
    float y,
    float z)
{
    return clip[0] * x + clip[1] * y + clip[2] * z + clip[3];
}

/** Check whether a view has no water clip.
 *
 * @param v The view
 * @return Whether all of its water clip is zero
 */
static bool water_test_unclipped(
    const box_render_view_t *v)
{
    return v->water_clip[0] == 0 && v->water_clip[1] == 0 &&
        v->water_clip[2] == 0 && v->water_clip[3] == 0;
}

/** Check that a water clip keeps the outdoors south of the entry and cuts the hall.
 *
 * @param clip The water clip
 */
static void water_test_clips_hall(
    const float *clip)
{
    test_assert(water_test_side(clip, 0, 1, -5) > 0);
    test_assert(water_test_side(clip, 3, 0, -20) > 0);
    test_assert(water_test_side(clip, 0, 1, 5) < 0);
    test_assert(water_test_side(clip, -3, 0.5f, 9) < 0);
}

/** Create the world of the rooms with the null backend.
 *
 * @param null Receives the backend
 * @return The world
 */
static ecs_world_t* water_test_world(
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
 * @param yaw Yaw of the camera
 * @param camera Receives the camera
 * @return The view
 */
static ecs_entity_t water_test_view(
    ecs_world_t *world,
    float x,
    float z,
    float yaw,
    ecs_entity_t *camera)
{
    *camera = ecs_new(world);
    ecs_set(world, *camera, Position, { x, 1.5f, z });
    ecs_set(world, *camera, Rotation, { 0, yaw, 0 });
    ecs_set(world, *camera, Camera, { .fov = 60, .near_ = 0.1f, .far_ = 500 });

    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = *camera,
        .culling = { .enabled = true, .portals = true }
    });

    return view;
}

/** Get a view of the packet the backend last received by its target.
 *
 * @param null The backend
 * @param target Target of the view, 0 for the surface
 * @return The view
 */
static const box_render_view_t* water_test_view_of(
    box_render_null_t *null,
    uint32_t target)
{
    const box_render_view_t *result = NULL;

    for (int32_t i = 0; i < ecs_vec_count(&null->last.views); i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&null->last.views, box_render_view_t, i);

        if (v->target == target) {
            result = v;
        }
    }

    test_assert(result != NULL);

    return result;
}

void PortalWater_opening_wet_and_clipped(void) {
    ecs_world_t *world = portal_test_world();
    box_portal_vis_t vis;
    box_render_packet_t packet;
    box_render_view_t view = {0};

    box_portal_vis_init(&vis);
    box_render_packet_init(&packet);

    /* Standing in the entry, the hall and the outdoors share region 0: the stencil keeps it
     * wet for the sea outside, and the plane of the entry keeps the water out of the hall. */
    water_test_marks(world, &vis, &packet, &view, 0.3f, WATER_TEST_ENTRY_Z, PORTAL_TEST_SOUTH);
    test_assert(portal_test_entries(&vis, 0) > 0);
    test_uint(view.stencil_clear & BOX_RENDER_STENCIL_DRY, 0);
    test_assert(!water_test_unclipped(&view));
    water_test_clips_hall(view.water_clip);

    box_render_packet_fini(&packet);
    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void PortalWater_window_region_wet(void) {
    ecs_world_t *world = portal_test_world();
    box_portal_vis_t vis;
    box_render_packet_t packet;
    box_render_view_t view = {0};

    box_portal_vis_init(&vis);
    box_render_packet_init(&packet);

    /* From the middle of the hall the outdoors is seen through the entry in a region of its
     * own: that region is wet, the hall's region 0 is dry and nothing clips the water. */
    water_test_marks(world, &vis, &packet, &view, 0, 5, PORTAL_TEST_SOUTH);
    test_assert(portal_test_entries(&vis, 0) > 0);
    test_uint(view.stencil_clear & BOX_RENDER_STENCIL_DRY, BOX_RENDER_STENCIL_DRY);
    test_assert(view.mark_count > 0);
    test_assert(view.outdoor_regions != 0);
    test_assert((view.outdoor_regions & 1u) == 0);
    test_assert(water_test_unclipped(&view));

    int32_t wet = 0;

    for (int32_t i = 0; i < view.mark_count; i ++) {
        const box_render_portal_mark_t *mark = ecs_vec_get_t(
            &packet.portal_marks, box_render_portal_mark_t, view.mark_first + i);

        test_uint(mark->parent & BOX_RENDER_STENCIL_DRY, BOX_RENDER_STENCIL_DRY);
        if (!(mark->child & BOX_RENDER_STENCIL_DRY)) {
            wet ++;
        }
    }

    test_assert(wet > 0);

    box_render_packet_fini(&packet);
    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void PortalWater_room_dry(void) {
    ecs_world_t *world = portal_test_world();
    box_portal_vis_t vis;
    box_render_packet_t packet;
    box_render_view_t view = {0};

    box_portal_vis_init(&vis);
    box_render_packet_init(&packet);

    /* In the store facing the shut door of the vault no entry sees the outdoors: every region
     * is dry and nothing clips the water. */
    water_test_marks(world, &vis, &packet, &view, 10, 5, PORTAL_TEST_EAST);
    test_int(portal_test_entries(&vis, 0), 0);
    test_uint(view.stencil_clear & BOX_RENDER_STENCIL_DRY, BOX_RENDER_STENCIL_DRY);
    test_uint(view.outdoor_regions, 0);
    test_assert(water_test_unclipped(&view));

    box_render_packet_fini(&packet);
    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void PortalWater_camera_view_clipped(void) {
    box_render_null_t *null;
    ecs_world_t *world = water_test_world(&null);
    ecs_entity_t camera;

    water_test_view(world, 0.3f, WATER_TEST_ENTRY_Z, PORTAL_TEST_SOUTH, &camera);

    /* The view of a camera standing in the entry clips its water by the entry */
    ecs_progress(world, 0.1f);
    box_render_sync(world);
    const box_render_view_t *v = water_test_view_of(null, 0);
    test_assert(!water_test_unclipped(v));
    water_test_clips_hall(v->water_clip);

    /* Once the camera stands in the middle of the hall, the view no longer clips */
    ecs_set(world, camera, Position, { 0, 1.5f, 5 });
    ecs_progress(world, 0.1f);
    box_render_sync(world);
    v = water_test_view_of(null, 0);
    test_assert(water_test_unclipped(v));

    ecs_fini(world);
    box_render_null_free(null);
}

void PortalWater_capture_copies_clip(void) {
    box_render_null_t *null;
    ecs_world_t *world = water_test_world(&null);
    ecs_entity_t camera;

    water_test_view(world, 0.3f, WATER_TEST_ENTRY_Z, PORTAL_TEST_SOUTH, &camera);
    ecs_progress(world, 0.1f);
    box_render_sync(world);

    /* A capture of the camera of a view takes the regions of that view, its water clip too */
    test_int(box_render_capture(world, &(box_render_capture_desc_t){
        .camera = camera, .width = 16, .height = 16, .path = "water_clip.png"}), 0);
    ecs_progress(world, 0.1f);
    box_render_sync(world);

    const box_render_view_t *source = water_test_view_of(null, 0);
    const box_render_view_t *v = water_test_view_of(null, BOX_RENDER_CAPTURE_TARGET_FIRST);
    test_assert(!water_test_unclipped(source));
    test_uint(v->camera, camera);
    test_uint(v->stencil_clear, source->stencil_clear);
    for (int32_t i = 0; i < 4; i ++) {
        test_flt(v->water_clip[i], source->water_clip[i]);
    }

    water_test_clips_hall(v->water_clip);

    ecs_fini(world);
    box_render_null_free(null);
}
