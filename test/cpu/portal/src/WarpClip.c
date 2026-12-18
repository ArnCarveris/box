/**
 * @file WarpClip.c
 * @brief Tests of the plane a warp feed clips at: the far end of the warp, keeping the space the
 * warp leads to (box_portal_warp_clip), made the oblique near plane of the view of the feed
 * camera (box_render_view_near_clip).
 *
 * Seen from above, x to the right and z down, as in the WarpFeed render test: ga in a faces -z,
 * gb in b faces +z and links ga. A camera in a at z 8 that looks at ga comes out behind gb, at
 * z 11 outside b, and looks along -z through gb at what stands in b.
 *
 *   z  0  +-----------+        +-----------+
 *   z  2  |   =ga=    |        |           |
 *   z  5  |           |        |   =gb=    |
 *   z  8  |     o     |        |           |
 *   z 10  +-----------+        +-----------+
 *   z 11                             o
 *        x -5         5      x 95        105
 */

#include "portal_test.h"
#include "render_packet.h"
#include "reflect.h"

/** The two rooms and the warp */
static const char *warp_clip_rooms =
    "using box.transform\n"
    "using box.space\n"
    "using box.portal\n"
    "rooms {\n"
    "  a { VisSpace: {shape: [{-5, 0}, {5, 0}, {5, 10}, {-5, 10}], height: 3} }\n"
    "  b { VisSpace: {shape: [{95, 0}, {105, 0}, {105, 10}, {95, 10}], height: 3} }\n"
    "  ga {\n"
    "    Position: {0, 1.2, 2}\n"
    "    VisPortal: {kind: Door, size: {2, 2.4}, normal: {0, 0, -1}, front: a}\n"
    "  }\n"
    "  gb {\n"
    "    Position: {100, 1.2, 5}\n"
    "    VisPortal: {kind: Door, size: {2, 2.4}, normal: {0, 0, 1}, front: b, link: ga}\n"
    "  }\n"
    "}\n";

/** Create a world with the rooms and build its index.
 *
 * @return The world
 */
static ecs_world_t* warp_clip_world(void)
{
    ecs_world_t *world = ecs_init();

    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "warp_clip", warp_clip_rooms, NULL), 0);
    ecs_progress(world, 0.1f);

    return world;
}

/** Get the far end of the warp, gb.
 *
 * @param world The world
 * @return The portal of gb
 */
static const box_portal_portal_t* warp_clip_far(
    ecs_world_t *world)
{
    const box_portal_index_t *index = box_portal_index(world);
    int32_t at = box_portal_index_portal(index, ecs_lookup(world, "rooms.gb"));

    test_assert(at >= 0);

    return ecs_vec_get_t(&index->portals, box_portal_portal_t, at);
}

/** Get the side of a plane a point is on.
 *
 * @param plane The plane
 * @param x X of the point
 * @param y Y of the point
 * @param z Z of the point
 * @return Its signed distance
 */
static double warp_clip_side(
    const double plane[4],
    double x,
    double y,
    double z)
{
    return plane[0] * x + plane[1] * y + plane[2] * z + plane[3];
}

/** Project a world point with a projection and a view matrix.
 *
 * @param proj The projection
 * @param view The view matrix
 * @param z Z of the point, at x 100 and y 1.2
 * @param out Receives the clip position
 */
static void warp_clip_project(
    mat4 proj,
    mat4 view,
    float z,
    vec4 out)
{
    mat4 view_proj;
    vec4 point = {100, 1.2f, z, 1};

    glm_mat4_mul(proj, view, view_proj);
    glm_mat4_mulv(view_proj, point, out);
}

void WarpClip_plane_keeps_far_space(void) {
    ecs_world_t *world = warp_clip_world();
    const box_portal_portal_t *far = warp_clip_far(world);
    dvec3 eye = {100, 1.2, 11};
    double plane[4];

    test_assert(far->link >= 0);
    test_bool(box_portal_warp_clip(far, eye, plane), true);
    test_assert(warp_clip_side(plane, 100, 1.5, 0.5) > 0);
    test_assert(warp_clip_side(plane, 100, 1.2, 8) < 0);
    test_assert(warp_clip_side(plane, 100, 1.2, 11) < 0);
    test_assert(fabs(warp_clip_side(plane, 99, 0.5, 5)) < 1e-6);

    ecs_fini(world);
}

void WarpClip_eye_in_far_space(void) {
    ecs_world_t *world = warp_clip_world();
    const box_portal_portal_t *far = warp_clip_far(world);
    dvec3 eye = {100, 1.2, 2};
    double plane[4];

    test_bool(box_portal_warp_clip(far, eye, plane), false);

    ecs_fini(world);
}

void WarpClip_oblique_cuts_at_far_end(void) {
    Camera camera = {.fov = 40, .near_ = 0.05f, .far_ = 300};
    box_render_view_t v = {0};
    mat4 proj, clipped;
    vec4 on, between, beyond, plain;

    glm_mat4_identity(v.camera_transform);
    glm_vec3_copy((vec3){100, 1.2f, 11}, v.camera_transform[3]);
    glm_mat4_inv(v.camera_transform, v.view_matrix);
    glm_vec4_copy((vec4){0, 0, -1, 5}, v.near_clip);
    box_camera_projection(&camera, 96, 64, proj);

    test_bool(box_render_view_near_clip(&v, proj, clipped), true);

    warp_clip_project(clipped, v.view_matrix, 5, on);
    warp_clip_project(clipped, v.view_matrix, 8, between);
    warp_clip_project(clipped, v.view_matrix, 1, beyond);
    warp_clip_project(proj, v.view_matrix, 1, plain);

    test_flt(on[2] / on[3], 1);
    test_assert(between[2] > between[3]);
    test_assert(beyond[2] >= 0 && beyond[2] < beyond[3]);
    test_flt(beyond[0], plain[0]);
    test_flt(beyond[1], plain[1]);
    test_flt(beyond[3], plain[3]);
}

void WarpClip_no_plane_keeps_projection(void) {
    Camera camera = {.fov = 40, .near_ = 0.05f, .far_ = 300};
    box_render_view_t v = {0};
    mat4 proj, clipped;
    int32_t i, j;

    glm_mat4_identity(v.camera_transform);
    glm_mat4_identity(v.view_matrix);
    box_camera_projection(&camera, 96, 64, proj);

    test_bool(box_render_view_near_clip(&v, proj, clipped), false);

    for (i = 0; i < 4; i ++) {
        for (j = 0; j < 4; j ++) {
            test_flt(clipped[i][j], proj[i][j]);
        }
    }
}
