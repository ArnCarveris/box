/**
 * @file PortalPass.c
 * @brief A pass (a pass_through portal) in the rooms of test/assets/portal/rooms.flecs: the
 * opening between the hall and the store at x 5 made a pass. An eye that stands in it shares its
 * stencil region with the store; an eye that sees it from afar marks the store a region of its
 * own.
 */

#include "portal_test.h"
#include "render.h"
#include "portal_marks.h"

/** Make the opening between the hall and the store a pass.
 *
 * @param world The world
 */
static void pass_test_make(
    ecs_world_t *world)
{
    ecs_entity_t portal = ecs_lookup(world, "rooms.hall_store");
    test_assert(portal != 0);

    VisPortal *data = ecs_get_mut(world, portal, VisPortal);
    data->pass_through = true;
    ecs_modified(world, portal, VisPortal);
}

/** Get the one entry of a sector in a traversal.
 *
 * @param vis The traversal
 * @param sector Index of the sector
 * @return The entry
 */
static const box_portal_entry_t* pass_test_entry(
    const box_portal_vis_t *vis,
    int32_t sector)
{
    const box_portal_entry_t *result = NULL;

    test_int(portal_test_entries(vis, sector), 1);

    for (int32_t i = 0; i < ecs_vec_count(&vis->entries); i ++) {
        const box_portal_entry_t *e = ecs_vec_get_t(&vis->entries, box_portal_entry_t, i);

        if (e->sector == sector) {
            result = e;
        }
    }

    return result;
}

void PortalPass_standing_shares_region(void) {
    ecs_world_t *world = portal_test_world();
    box_portal_vis_t vis;
    box_render_packet_t packet;
    box_render_view_t view = {0};
    vec3 eye = { 4.91f, 1.5f, 5 };
    vec3 clipped[BOX_PORTAL_POLY_MAX];

    pass_test_make(world);
    box_portal_vis_init(&vis);
    box_render_packet_init(&packet);

    /* 9 cm in front of the pass, nearer than the near plane, turned off its normal: the near
     * plane leaves only a sliver of the opening on screen */
    portal_test_traverse(world, &vis, eye[0], eye[1], eye[2], PORTAL_TEST_EAST + 0.4f);
    int32_t store_sector = portal_test_sector(world, "rooms.store");
    const box_portal_entry_t *store = pass_test_entry(&vis, store_sector);
    test_assert(store != NULL);
    test_bool(store->standing, true);

    const box_portal_entry_t *root = ecs_vec_get_t(&vis.entries, box_portal_entry_t, 0);
    const box_portal_portal_t *pass = ecs_vec_get_t(
        &box_portal_index(world)->portals, box_portal_portal_t, store->via);
    test_assert(box_portal_clip(pass->verts, 4, root->planes, root->plane_count, clipped) >= 3);

    /* The store shares region 0 with the hall: no mark limits it to that sliver */
    box_render_portal_marks(box_portal_index(world), &vis, eye, &packet, &view);
    test_int(view.mark_count, 0);

    box_render_packet_fini(&packet);
    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void PortalPass_far_marks_region(void) {
    ecs_world_t *world = portal_test_world();
    box_portal_vis_t vis;
    box_render_packet_t packet;
    box_render_view_t view = {0};
    vec3 eye = { 0, 1.5f, 5 };

    pass_test_make(world);
    box_portal_vis_init(&vis);
    box_render_packet_init(&packet);

    /* From the middle of the hall the pass leaves the frustum whole, yet the eye does not stand
     * in it: the store is seen only through the opening, in a region of its own */
    portal_test_traverse(world, &vis, eye[0], eye[1], eye[2], PORTAL_TEST_EAST);
    int32_t store_sector = portal_test_sector(world, "rooms.store");
    const box_portal_entry_t *store = pass_test_entry(&vis, store_sector);
    test_assert(store != NULL);
    test_bool(store->whole, true);
    test_bool(store->standing, false);

    box_render_portal_marks(box_portal_index(world), &vis, eye, &packet, &view);
    test_assert(view.mark_count > 0);

    box_render_packet_fini(&packet);
    box_portal_vis_fini(&vis);
    ecs_fini(world);
}
