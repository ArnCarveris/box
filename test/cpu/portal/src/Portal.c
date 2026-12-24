/**
 * @file Portal.c
 * @brief Portal index and traversal: the sector of a point, the sides of a portal, closed
 * portals, frustum narrowing, the outdoors, occluders and the sectors that own what they hold.
 *
 * The rooms are those of test/assets/portal/rooms.flecs. The camera has a horizontal half
 * angle of about 45.7 degrees, so the expected results are worked out by hand from the plan.
 */

#include "portal_test.h"
#include "portal_marks.h"

void Portal_sector_at(void) {
    ecs_world_t *world = portal_test_world();
    ecs_entity_t hall = ecs_lookup(world, "rooms.hall");
    ecs_entity_t store = ecs_lookup(world, "rooms.store");
    ecs_entity_t vault = ecs_lookup(world, "rooms.vault");
    ecs_entity_t side = ecs_lookup(world, "rooms.side");

    test_assert(hall != 0);
    test_assert(box_view_sector_at(world, 0, (vec3){0, 1.5f, 5}) == hall);
    test_assert(box_view_sector_at(world, 0, (vec3){-4.9f, 0.1f, 0.1f}) == hall);
    test_assert(box_view_sector_at(world, 0, (vec3){10, 1.5f, 5}) == store);
    test_assert(box_view_sector_at(world, 0, (vec3){20, 1.5f, 5}) == vault);
    test_assert(box_view_sector_at(world, 0, (vec3){0, 1.5f, 15}) == side);

    ecs_fini(world);
}

void Portal_sector_at_outdoors(void) {
    ecs_world_t *world = portal_test_world();

    test_assert(box_view_sector_at(world, 0, (vec3){0, 1.5f, -5}) == 0);
    test_assert(box_view_sector_at(world, 0, (vec3){-6, 1.5f, 5}) == 0);
    test_assert(box_view_sector_at(world, 0, (vec3){0, 3.5f, 5}) == 0);
    test_assert(box_view_sector_at(world, 0, (vec3){0, -0.5f, 5}) == 0);
    test_assert(box_view_sector_at(world, 0, (vec3){30, 1.5f, 5}) == 0);

    ecs_fini(world);
}

void Portal_sector_at_bend(void) {
    ecs_world_t *world = portal_test_world();
    ecs_entity_t bend = ecs_lookup(world, "rooms.bend");

    test_assert(box_view_sector_at(world, 0, (vec3){47, 1.5f, 2}) == bend);
    test_assert(box_view_sector_at(world, 0, (vec3){42, 1.5f, 8}) == bend);
    test_assert(box_view_sector_at(world, 0, (vec3){47, 1.5f, 7}) == 0);

    ecs_fini(world);
}

void Portal_sector_boxes(void) {
    ecs_world_t *world = portal_test_world();
    const box_portal_index_t *index = box_portal_index(world);
    const box_sector_t *hall = ecs_vec_get_t(
        &index->sector->sectors, box_sector_t, portal_test_sector(world, "rooms.hall"));
    const box_sector_t *bend = ecs_vec_get_t(
        &index->sector->sectors, box_sector_t, portal_test_sector(world, "rooms.bend"));

    test_int(hall->box_count, 1);
    test_bool(hall->exact, true);
    test_int(bend->box_count, 2);
    test_bool(bend->exact, true);

    const box_sector_box_t *low = ecs_vec_get_t(&index->sector->boxes, box_sector_box_t, bend->box_first);
    const box_sector_box_t *high = low + 1;
    test_flt(low->min[0], 40);
    test_flt(low->max[0], 50);
    test_flt(low->min[2], 0);
    test_flt(low->max[2], 4);
    test_flt(high->min[0], 40);
    test_flt(high->max[0], 44);
    test_flt(high->min[2], 4);
    test_flt(high->max[2], 10);
    test_flt(high->min[1], 0);
    test_flt(high->max[1], 3);

    ecs_fini(world);
}

void Portal_portal_sides(void) {
    ecs_world_t *world = portal_test_world();
    const box_portal_index_t *index = box_portal_index(world);
    int32_t hall = portal_test_sector(world, "rooms.hall");
    int32_t store = portal_test_sector(world, "rooms.store");
    int32_t between = box_portal_index_portal(index, ecs_lookup(world, "rooms.hall_store"));
    int32_t entry = box_portal_index_portal(index, ecs_lookup(world, "rooms.entry"));

    test_assert(between >= 0);
    test_assert(entry >= 0);
    test_int(ecs_vec_count(&index->portals), 4);

    const box_portal_portal_t *p = ecs_vec_get_t(&index->portals, box_portal_portal_t, between);
    test_int(p->front, hall);
    test_int(p->back, store);
    test_flt(p->center[0], 5);
    test_flt(p->center[1], 1.2f);
    test_flt(p->center[2], 5);
    test_flt(p->min[2], 4);
    test_flt(p->max[2], 6);
    test_flt(p->min[1], 0);
    test_flt(p->max[1], 2.4f);

    p = ecs_vec_get_t(&index->portals, box_portal_portal_t, entry);
    test_int(p->front, hall);
    test_int(p->back, 0);

    ecs_fini(world);
}

void Portal_camera_sector_is_root(void) {
    ecs_world_t *world = portal_test_world();
    box_portal_vis_t vis;
    box_portal_vis_init(&vis);

    portal_test_traverse(world, &vis, 10, 1.5f, 5, PORTAL_TEST_EAST);
    test_int(vis.root, portal_test_sector(world, "rooms.store"));

    const box_portal_entry_t *root = ecs_vec_get_t(&vis.entries, box_portal_entry_t, 0);
    test_int(root->sector, vis.root);
    test_int(root->parent, -1);
    test_int(root->via, -1);
    test_int(root->depth, 0);
    test_bool(root->whole, true);

    portal_test_traverse(world, &vis, 0, 1.5f, -8, PORTAL_TEST_NORTH);
    test_int(vis.root, 0);

    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void Portal_closed_portal_blocks(void) {
    ecs_world_t *world = portal_test_world();
    ecs_entity_t portal = ecs_lookup(world, "rooms.store_vault");
    int32_t vault = portal_test_sector(world, "rooms.vault");
    int32_t store = portal_test_sector(world, "rooms.store");
    box_portal_vis_t vis;
    box_portal_vis_init(&vis);

    test_flt(ecs_get(world, portal, PortalCover)->open, 0);
    portal_test_traverse(world, &vis, -4, 1.5f, 5, PORTAL_TEST_EAST);
    test_int(portal_test_entries(&vis, store), 1);
    test_int(portal_test_entries(&vis, vault), 0);
    test_int(vis.closed, 1);
    test_bool(portal_test_sees(world, &vis, 10, 1, 5, 0.25f), true);
    test_bool(portal_test_sees(world, &vis, 20, 1, 5, 0.25f), false);

    portal_test_open(world, portal, 1);
    test_flt(ecs_get(world, portal, PortalCover)->open, 1);
    portal_test_traverse(world, &vis, -4, 1.5f, 5, PORTAL_TEST_EAST);
    test_int(portal_test_entries(&vis, vault), 1);
    test_int(vis.closed, 0);
    test_bool(portal_test_sees(world, &vis, 20, 1, 5, 0.25f), true);

    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void Portal_closed_room_sees_itself(void) {
    ecs_world_t *world = portal_test_world();
    box_portal_vis_t vis;
    box_portal_vis_init(&vis);

    portal_test_traverse(world, &vis, 20, 1.5f, 5, PORTAL_TEST_WEST);
    test_int(ecs_vec_count(&vis.entries), 1);
    test_int(vis.root, portal_test_sector(world, "rooms.vault"));
    test_int(vis.tested, 1);
    test_int(vis.passed, 0);
    test_int(vis.closed, 1);
    test_bool(vis.sky, false);
    test_bool(portal_test_sees(world, &vis, 20, 1, 8, 0.25f), true);
    test_bool(portal_test_sees(world, &vis, 10, 1, 5, 0.25f), false);
    test_bool(portal_test_sees(world, &vis, 0, 1, 5, 0.25f), false);
    test_bool(portal_test_sees(world, &vis, 30, 1, 5, 0.25f), false);

    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void Portal_frustum_narrows(void) {
    ecs_world_t *world = portal_test_world();
    int32_t store = portal_test_sector(world, "rooms.store");
    box_portal_vis_t vis;
    box_portal_vis_init(&vis);

    portal_test_traverse(world, &vis, -4, 1.5f, 3, PORTAL_TEST_EAST);
    test_int(portal_test_entries(&vis, store), 1);

    /* The opening spans z 4 to 6 at x 5, 9 from the eye: at x 10 it shows z 4.56 to 7.67. */
    test_bool(portal_test_sees(world, &vis, 10, 1, 6, 0.25f), true);
    test_bool(portal_test_sees(world, &vis, 10, 1, 2, 0.25f), false);
    test_bool(portal_test_sees(world, &vis, 10, 1, 9, 0.25f), false);
    test_bool(portal_test_sees(world, &vis, 6, 1, 9, 0.25f), false);
    test_bool(portal_test_sees(world, &vis, 0, 1, 9, 0.25f), true);

    int32_t i;
    for (i = 0; i < ecs_vec_count(&vis.entries); i ++) {
        const box_portal_entry_t *e = ecs_vec_get_t(&vis.entries, box_portal_entry_t, i);
        if (e->sector == store) {
            test_bool(e->whole, false);
            test_int(e->depth, 1);
            test_int(e->hull_count, 4);
            test_int(e->plane_count, 7);
            test_bool(e->from_front, true);
        }
    }

    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void Portal_frustum_narrows_twice(void) {
    ecs_world_t *world = portal_test_world();
    int32_t vault = portal_test_sector(world, "rooms.vault");
    box_portal_vis_t vis;
    box_portal_vis_init(&vis);

    portal_test_open(world, ecs_lookup(world, "rooms.store_vault"), 1);
    portal_test_traverse(world, &vis, -4, 1.5f, 5, PORTAL_TEST_EAST);
    test_int(portal_test_entries(&vis, vault), 1);

    /* The second opening, 19 from the eye, shows z 3.74 to 6.26 at x 20; the first alone
     * would show z 2.33 to 7.67. */
    test_bool(portal_test_sees(world, &vis, 20, 1, 5, 0.25f), true);
    test_bool(portal_test_sees(world, &vis, 20, 1, 7, 0.25f), false);
    test_bool(portal_test_sees(world, &vis, 20, 1, 3, 0.25f), false);
    test_bool(portal_test_sees(world, &vis, 10, 1, 7, 0.25f), false);
    test_bool(portal_test_sees(world, &vis, 10, 1, 6, 0.25f), true);

    int32_t i;
    for (i = 0; i < ecs_vec_count(&vis.entries); i ++) {
        const box_portal_entry_t *e = ecs_vec_get_t(&vis.entries, box_portal_entry_t, i);
        if (e->sector == vault) {
            test_int(e->depth, 2);
        }
    }

    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void Portal_portal_out_of_frustum(void) {
    ecs_world_t *world = portal_test_world();
    box_portal_vis_t vis;
    box_portal_vis_init(&vis);

    portal_test_traverse(world, &vis, 0, 1.5f, 2, PORTAL_TEST_NORTH);
    test_int(portal_test_entries(&vis, portal_test_sector(world, "rooms.side")), 1);
    test_int(portal_test_entries(&vis, portal_test_sector(world, "rooms.store")), 0);
    test_int(portal_test_entries(&vis, 0), 0);
    test_int(ecs_vec_count(&vis.entries), 2);
    test_bool(portal_test_sees(world, &vis, 10, 1, 5, 0.25f), false);
    test_bool(portal_test_sees(world, &vis, 0, 1, 15, 0.25f), true);

    portal_test_traverse(world, &vis, 0, 1.5f, 5, PORTAL_TEST_WEST);
    test_int(ecs_vec_count(&vis.entries), 1);
    test_int(vis.tested, 3);
    test_int(vis.passed, 0);

    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void Portal_outdoors_through_portal(void) {
    ecs_world_t *world = portal_test_world();
    box_portal_vis_t vis;
    box_portal_vis_init(&vis);

    portal_test_traverse(world, &vis, 0, 1.5f, 5, PORTAL_TEST_SOUTH);
    test_int(portal_test_entries(&vis, 0), 1);
    test_bool(vis.sky, true);

    /* The opening spans x -1 to 1 at z 0, 5 from the eye: at z -5 it shows x -2 to 2. */
    test_bool(portal_test_sees(world, &vis, 0, 1, -5, 0.25f), true);
    test_bool(portal_test_sees(world, &vis, 6, 1, -5, 0.25f), false);
    test_bool(portal_test_sees(world, &vis, 0, 1, 25, 0.25f), false);
    test_bool(portal_test_sees(world, &vis, -8, 1, 5, 0.25f), false);

    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void Portal_from_outdoors(void) {
    ecs_world_t *world = portal_test_world();
    int32_t hall = portal_test_sector(world, "rooms.hall");
    box_portal_vis_t vis;
    box_portal_vis_init(&vis);

    portal_test_traverse(world, &vis, 0, 1.5f, -8, PORTAL_TEST_NORTH);
    test_int(vis.root, 0);
    test_int(portal_test_entries(&vis, hall), 1);
    test_int(portal_test_entries(&vis, portal_test_sector(world, "rooms.side")), 1);
    test_int(portal_test_entries(&vis, portal_test_sector(world, "rooms.store")), 0);
    test_bool(portal_test_sees(world, &vis, 30, 1, -5, 0.25f), true);
    test_bool(portal_test_sees(world, &vis, 0, 1, 5, 0.25f), true);
    test_bool(portal_test_sees(world, &vis, -4.5f, 1, 1, 0.25f), false);
    test_bool(portal_test_sees(world, &vis, 10, 1, 5, 0.25f), false);

    int32_t i;
    for (i = 0; i < ecs_vec_count(&vis.entries); i ++) {
        const box_portal_entry_t *e = ecs_vec_get_t(&vis.entries, box_portal_entry_t, i);
        if (e->sector == hall) {
            test_bool(e->from_front, false);
        }
    }

    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void Portal_wrong_side_not_entered(void) {
    ecs_world_t *world = portal_test_world();
    int32_t hall = portal_test_sector(world, "rooms.hall");
    box_portal_vis_t vis;
    box_portal_vis_init(&vis);

    /* From the side room the hall is entered once, never back through the same opening. */
    portal_test_traverse(world, &vis, 0, 1.5f, 15, PORTAL_TEST_SOUTH);
    test_int(portal_test_entries(&vis, hall), 1);
    test_int(portal_test_entries(&vis, portal_test_sector(world, "rooms.side")), 1);
    test_int(portal_test_entries(&vis, 0), 1);

    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void Portal_eye_in_opening(void) {
    ecs_world_t *world = portal_test_world();
    int32_t store = portal_test_sector(world, "rooms.store");
    box_portal_vis_t vis;
    int32_t i, found = 0;
    box_portal_vis_init(&vis);

    portal_test_traverse(world, &vis, 4.8f, 1.5f, 5, PORTAL_TEST_WEST);
    for (i = 0; i < ecs_vec_count(&vis.entries); i ++) {
        const box_portal_entry_t *e = ecs_vec_get_t(&vis.entries, box_portal_entry_t, i);
        if (e->sector == store) {
            test_bool(e->whole, true);
            found ++;
        }
    }

    test_int(found, 1);
    test_bool(portal_test_sees(world, &vis, 10, 1, 9, 0.25f), true);

    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void Portal_eye_in_opening_not_reentered(void) {
    ecs_world_t *world = portal_test_world();
    int32_t hall = portal_test_sector(world, "rooms.hall");
    box_portal_vis_t vis;
    box_portal_vis_init(&vis);

    test_int(ecs_script_run(world, "west_window",
        "using box.transform\n"
        "using box.view\n"
        "using box.portal\n"
        "rooms {\n"
        "  hall_west {\n"
        "    Position: {-5, 1.5, 5}\n"
        "    Portal\n"
        "    AreaRect: {size: {3, 1.5}, normal: {-1, 0, 0}}\n"
        "  }\n"
        "}\n", NULL), 0);
    ecs_progress(world, 0.1f);

    /* The eye stands in the entry and looks out of the west window: the outdoors behind the
     * window does not lead back into the hall through the entry the eye stands in. */
    portal_test_traverse(world, &vis, 0.3f, 1.5f, 0.2f, PORTAL_TEST_WEST + 0.6f);
    test_int(vis.root, hall);
    test_int(portal_test_entries(&vis, hall), 1);
    test_int(portal_test_entries(&vis, 0), 2);

    /* The outdoors shares the region of the eye through the entry, so the window marks
     * nothing that would reset the depth of the outdoors drawn in front of it. */
    box_render_packet_t packet;
    box_render_view_t view = {0};
    vec3 eye = { 0.3f, 1.5f, 0.2f };
    box_render_packet_init(&packet);
    box_render_portal_marks(box_portal_index(world), &vis, eye, &packet, &view);
    test_int(view.mark_count, 0);
    test_int(view.region_count, 0);

    box_render_packet_fini(&packet);
    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void Portal_cover_keeps_index(void) {
    ecs_world_t *world = portal_test_world();
    ecs_entity_t portal = ecs_lookup(world, "rooms.hall_store");
    AreaRect rect = *ecs_get(world, portal, AreaRect);
    const box_portal_index_t *index = box_portal_index(world);
    int32_t builds = index->builds;

    /* A cover that moves, the same rectangle again and a rectangle of no portal build nothing */
    portal_test_open(world, portal, 0);
    index = box_portal_index(world);
    test_flt(ecs_vec_get_t(&index->portals, box_portal_portal_t,
        box_portal_index_portal(index, portal))->open, 0);
    ecs_set_ptr(world, portal, AreaRect, &rect);
    ecs_set(world, ecs_new(world), AreaRect, { .size = {1, 1}, .normal = {1, 0, 0} });
    test_int(box_portal_index(world)->builds, builds);

    ecs_remove(world, portal, PortalCover);
    index = box_portal_index(world);
    test_int(index->builds, builds);
    test_flt(ecs_vec_get_t(&index->portals, box_portal_portal_t,
        box_portal_index_portal(index, portal))->open, 1);

    rect.size[0] *= 0.5f;
    ecs_set_ptr(world, portal, AreaRect, &rect);
    test_int(box_portal_index(world)->builds, builds + 1);

    ecs_fini(world);
}

void Portal_pass_through_keeps_frustum(void) {
    ecs_world_t *world = portal_test_world();
    ecs_entity_t portal = ecs_lookup(world, "rooms.hall_store");
    box_portal_vis_t vis;
    box_portal_vis_init(&vis);

    portal_test_traverse(world, &vis, -4, 1.5f, 3, PORTAL_TEST_EAST);
    test_bool(portal_test_sees(world, &vis, 10, 1, 2, 0.25f), false);

    ecs_add_id(world, portal, PortalPassThrough);

    portal_test_traverse(world, &vis, -4, 1.5f, 3, PORTAL_TEST_EAST);
    test_bool(portal_test_sees(world, &vis, 10, 1, 2, 0.25f), true);

    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void Portal_sky_only(void) {
    ecs_world_t *world = portal_test_world();
    ecs_entity_t portal = ecs_lookup(world, "rooms.entry");
    box_portal_vis_t vis;
    box_portal_vis_init(&vis);

    ecs_add_id(world, portal, PortalSkyOnly);

    portal_test_traverse(world, &vis, 0, 1.5f, 5, PORTAL_TEST_SOUTH);
    test_bool(vis.sky, true);
    test_int(portal_test_entries(&vis, 0), 1);
    test_bool(portal_test_sees(world, &vis, 0, 1, -5, 0.25f), false);
    test_bool(portal_test_sees(world, &vis, 0, 1, 5, 0.25f), true);

    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void Portal_occluder_hides_portal(void) {
    ecs_world_t *world = portal_test_world();
    int32_t store = portal_test_sector(world, "rooms.store");
    box_portal_vis_t vis;
    box_portal_vis_init(&vis);

    portal_test_traverse(world, &vis, -4, 1.5f, 5, PORTAL_TEST_EAST);
    test_int(portal_test_entries(&vis, store), 1);
    test_int(vis.occluded, 0);

    ecs_entity_t wall = ecs_new_w_pair(world, EcsChildOf, ecs_lookup(world, "rooms"));
    ecs_set(world, wall, Position, { 2, 1.5f, 5 });
    ecs_add_id(world, wall, Occluder);
    ecs_set(world, wall, AreaRect, { .size = {6, 3}, .normal = {1, 0, 0} });
    ecs_progress(world, 0.1f);

    portal_test_traverse(world, &vis, -4, 1.5f, 5, PORTAL_TEST_EAST);
    test_int(portal_test_entries(&vis, store), 0);
    test_int(vis.occluded, 1);
    test_bool(portal_test_sees(world, &vis, 10, 1, 5, 0.25f), false);

    /* Past the occluder nothing hides the opening. */
    portal_test_traverse(world, &vis, 3, 1.5f, 5, PORTAL_TEST_EAST);
    test_int(portal_test_entries(&vis, store), 1);

    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void Portal_owner_own_pair(void) {
    ecs_world_t *world = portal_test_world();
    ecs_entity_t hall = ecs_lookup(world, "rooms.hall");
    ecs_entity_t store = ecs_lookup(world, "rooms.store");
    ecs_entity_t desk = ecs_new(world);
    const box_portal_index_t *index = box_portal_index(world);

    ecs_add_pair(world, desk, InSector, hall);
    test_assert(box_sector_owner(world, desk) == hall);
    test_int(box_sector_owner_code(index->sector, hall),
        box_sector_index_at(index->sector, 0, (vec3){0, 1, 5}) + 1);

    /* An entity has one owner: a new pair replaces the old. */
    ecs_add_pair(world, desk, InSector, store);
    test_assert(box_sector_owner(world, desk) == store);
    test_bool(ecs_has_pair(world, desk, InSector, hall), false);

    ecs_fini(world);
}

void Portal_owner_inherited(void) {
    ecs_world_t *world = portal_test_world();
    ecs_entity_t hall = ecs_lookup(world, "rooms.hall");
    ecs_entity_t store = ecs_lookup(world, "rooms.store");

    test_int(ecs_script_run(world, NULL,
        "using box.view\n"
        "using box.portal\n"
        "prefab Lamp {\n"
        "  shade {}\n"
        "}\n"
        "lamp : Lamp { (InSector, rooms.hall) }\n"
        "group {\n"
        "  (InSector, rooms.store)\n"
        "  crate {\n"
        "    lid {}\n"
        "  }\n"
        "  bin { (InSector, rooms.hall) }\n"
        "}\n", NULL), 0);

    /* The part of a prefab instance is owned with the instance, a descendant by its nearest
     * owned ancestor. */
    ecs_iter_t it = ecs_children(world, ecs_lookup(world, "lamp"));
    ecs_entity_t shade = 0;
    while (ecs_children_next(&it)) {
        if (!shade && it.count) {
            shade = it.entities[0];
        }
    }

    test_assert(shade != 0);
    test_assert(box_sector_owner(world, shade) == hall);
    test_assert(box_sector_owner(world, ecs_lookup(world, "group.crate.lid")) == store);
    test_assert(box_sector_owner(world, ecs_lookup(world, "group.bin")) == hall);

    ecs_fini(world);
}

void Portal_owner_of_portal(void) {
    ecs_world_t *world = portal_test_world();
    ecs_entity_t hall_store = ecs_lookup(world, "rooms.hall_store");
    ecs_entity_t store_vault = ecs_lookup(world, "rooms.store_vault");
    ecs_entity_t entry = ecs_lookup(world, "rooms.entry");
    ecs_entity_t frame = ecs_new(world);
    ecs_entity_t panel = ecs_new_w_pair(world, EcsChildOf, store_vault);
    const box_portal_index_t *index = box_portal_index(world);
    uint32_t hall = (uint32_t)box_sector_index_at(index->sector, 0, (vec3){0, 1, 5}) + 1u;
    uint32_t store = (uint32_t)box_sector_index_at(index->sector, 0, (vec3){10, 1, 5}) + 1u;
    uint32_t vault = (uint32_t)box_sector_index_at(index->sector, 0, (vec3){20, 1, 5}) + 1u;
    uint32_t code;

    /* A frame owned by a portal belongs to both its sectors. */
    ecs_add_pair(world, frame, InSector, hall_store);
    test_assert(box_sector_owner(world, frame) == hall_store);
    code = box_sector_owner_code(index->sector, hall_store);
    test_bool(code == hall + store * BOX_SECTOR_OWNER_SECOND ||
        code == store + hall * BOX_SECTOR_OWNER_SECOND, true);

    /* What a portal carries without a pair of its own, a door panel, is owned by the portal. */
    test_assert(box_sector_owner(world, panel) == store_vault);
    code = box_sector_owner_code(index->sector, store_vault);
    test_bool(code == store + vault * BOX_SECTOR_OWNER_SECOND ||
        code == vault + store * BOX_SECTOR_OWNER_SECOND, true);

    /* The entry leads outdoors: its other sector is the outdoors. */
    code = box_sector_owner_code(index->sector, entry);
    test_bool(code == hall + BOX_SECTOR_OWNER_OUTDOORS * BOX_SECTOR_OWNER_SECOND ||
        code == BOX_SECTOR_OWNER_OUTDOORS + hall * BOX_SECTOR_OWNER_SECOND, true);

    ecs_fini(world);
}

void Portal_unowned_is_outdoors(void) {
    ecs_world_t *world = portal_test_world();
    const box_portal_index_t *index = box_portal_index(world);
    ecs_entity_t crate = ecs_new(world);
    box_portal_vis_t vis;
    box_portal_vis_init(&vis);

    /* Standing in the hall gives no owner: only the pair does. */
    ecs_set(world, crate, Position, {0, 0.5f, 5});
    test_assert(box_sector_owner(world, crate) == 0);
    test_int(box_sector_owner_code(index->sector, 0), BOX_SECTOR_OWNER_OUTDOORS);

    /* From the hall, looking north, the outdoors is not seen: an unowned box in the hall is
     * not drawn, one the hall owns is. */
    portal_test_traverse(world, &vis, 0, 1.5f, 3, PORTAL_TEST_NORTH);
    test_bool(portal_test_sees_owned(world, &vis, BOX_SECTOR_OWNER_OUTDOORS, 0, 1, 5, 0.25f),
        false);
    test_bool(portal_test_sees(world, &vis, 0, 1, 5, 0.25f), true);

    /* Looking south through the entry the outdoors is seen, and what stands there. */
    portal_test_traverse(world, &vis, 0, 1.5f, 5, PORTAL_TEST_SOUTH);
    test_bool(portal_test_sees_owned(world, &vis, BOX_SECTOR_OWNER_OUTDOORS, 0, 1, -3, 0.25f),
        true);

    /* An owner the index does not hold, here an entity without Sector, is seen by every
     * view. */
    test_int(box_sector_owner_code(index->sector, crate), 0);
    test_bool(portal_test_sees_owned(world, &vis, 0, 100, 1, 100, 0.25f), true);

    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void Portal_owned_seen_only_with_sector(void) {
    ecs_world_t *world = portal_test_world();
    const box_portal_index_t *index = box_portal_index(world);
    uint32_t store = box_sector_owner_code(index->sector, ecs_lookup(world, "rooms.store"));
    uint32_t vault = box_sector_owner_code(index->sector, ecs_lookup(world, "rooms.vault"));
    uint32_t door = box_sector_owner_code(index->sector, ecs_lookup(world, "rooms.store_vault"));
    uint32_t hall_store = box_sector_owner_code(index->sector,
        ecs_lookup(world, "rooms.hall_store"));
    box_portal_vis_t vis;
    box_portal_vis_init(&vis);

    /* From the closed vault only the vault is seen. The panel of its door, which the portal
     * owns, is drawn; what the store owns is not, even where it pokes into the vault. */
    portal_test_traverse(world, &vis, 20, 1.5f, 5, PORTAL_TEST_WEST);
    test_bool(portal_test_sees_owned(world, &vis, door, 15, 1.2f, 5, 0.05f), true);
    test_bool(portal_test_sees_owned(world, &vis, vault, 18, 1, 5, 0.25f), true);
    test_bool(portal_test_sees_owned(world, &vis, store, 15.2f, 1, 5, 0.5f), false);
    test_bool(portal_test_sees_owned(world, &vis, store, 10, 1, 5, 0.25f), false);

    /* From the hall, looking away from the store, the frame of the opening to the store is
     * seen with the hall; a crate of the store standing in the hall is not. */
    portal_test_traverse(world, &vis, 0, 1.5f, 5, PORTAL_TEST_WEST);
    test_bool(portal_test_sees_owned(world, &vis, hall_store, 5, 1.2f, 4, 0.15f), true);
    test_bool(portal_test_sees_owned(world, &vis, store, 4, 1, 5, 0.25f), false);

    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void Portal_block_layout(void) {
    ecs_world_t *world = portal_test_world();
    ecs_vec_t block;
    box_portal_vis_t vis;
    box_portal_vis_init(&vis);
    ecs_vec_init_t(NULL, &block, vec4, 0);

    portal_test_traverse(world, &vis, 20, 1.5f, 5, PORTAL_TEST_WEST);
    test_bool(box_portal_block_pack(box_portal_index(world), &vis, NULL, &block,
        BOX_PORTAL_BLOCK_MAX), true);

    /* The outdoors and five sectors, a slot each; only the vault is seen, whole. */
    const vec4 *data = ecs_vec_first_t(&block, vec4);
    test_flt(data[0][0], 6);
    test_flt(data[0][3], 0);
    test_int(ecs_vec_count(&block), 6);

    int32_t i, whole = 0, unseen = 0;
    for (i = 1; i < 6; i ++) {
        whole += data[i][1] < 0;
        unseen += data[i][1] == 0;
    }

    test_int(whole, 1);
    test_int(unseen, 4);

    /* A block that does not fit is not written. */
    ecs_vec_clear(&block);
    test_bool(box_portal_block_pack(box_portal_index(world), &vis, NULL, &block, 4), false);
    test_int(ecs_vec_count(&block), 0);

    ecs_vec_fini_t(NULL, &block, vec4);
    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void Portal_block_sees_unbounded(void) {
    /* A block of the outdoors and sector 1, seen through one entry whose planes face along an
     * axis, as they do for an eye square to a doorway. What has no bounds, such as a particle
     * pool, is seen, though half its size does not fit a float when it is taken of the sum. */
    vec4 block[2 + BOX_PORTAL_BLOCK_PLANES] = {{2, 0, 0, 0}, {2, 1, 0, 0}};
    const vec3 min = {-FLT_MAX, -FLT_MAX, -FLT_MAX}, max = {FLT_MAX, FLT_MAX, FLT_MAX};
    const vec3 low = {-9, 0, 0}, high = {-8, 1, 1};
    int32_t i;
    for (i = 0; i < BOX_PORTAL_BLOCK_PLANES; i ++) {
        block[2 + i][0] = 1;
    }

    test_bool(box_portal_block_sees((const vec4*)block, 2, min, max), true);
    test_bool(box_portal_block_sees((const vec4*)block, 2, low, high), false);
}

void Portal_block_without_sectors(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_progress(world, 0.1f);

    ecs_vec_t block;
    box_portal_vis_t vis;
    box_portal_vis_init(&vis);
    ecs_vec_init_t(NULL, &block, vec4, 0);

    test_bool(box_sector_index_has(box_portal_index(world)->sector, 0), false);
    portal_test_traverse(world, &vis, 0, 1.5f, 5, PORTAL_TEST_WEST);
    test_int(ecs_vec_count(&vis.entries), 1);
    test_int(vis.root, 0);
    test_bool(box_portal_block_pack(box_portal_index(world), &vis, NULL, &block,
        BOX_PORTAL_BLOCK_MAX), false);

    ecs_vec_fini_t(NULL, &block, vec4);
    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void Portal_scene_scoping(void) {
    ecs_world_t *world = portal_test_world();

    test_int(ecs_script_run(world, NULL,
        "using box.view\n"
        "using box.view\n"
        "using box.portal\n"
        "other {\n"
        "  Scene: {}\n"
        "  room {\n"
        "    Sector\n"
        "    AreaVolume: {shape: [{100, 0}, {110, 0}, {110, 10}, {100, 10}], height: 3}\n"
        "  }\n"
        "}\n", NULL), 0);
    ecs_progress(world, 0.1f);

    ecs_entity_t other = ecs_lookup(world, "other");
    ecs_entity_t room = ecs_lookup(world, "other.room");
    const box_portal_index_t *index = box_portal_index(world);

    test_assert(room != 0);
    test_assert(box_view_sector_at(world, 0, (vec3){105, 1.5f, 5}) == 0);
    test_assert(box_view_sector_at(world, other, (vec3){105, 1.5f, 5}) == room);
    test_assert(box_view_sector_at(world, other, (vec3){0, 1.5f, 5}) == 0);
    test_bool(box_sector_index_has(index->sector, 0), true);
    test_bool(box_sector_index_has(index->sector, other), true);

    ecs_fini(world);
}

void Portal_index_follows_changes(void) {
    ecs_world_t *world = portal_test_world();
    ecs_entity_t portal = ecs_lookup(world, "rooms.hall_store");
    ecs_entity_t side = ecs_lookup(world, "rooms.side");
    const box_portal_index_t *index = box_portal_index(world);
    int32_t builds = index->builds;

    /* An unchanged frame does not build the index again. */
    ecs_progress(world, 0.1f);
    index = box_portal_index(world);
    test_int(index->builds, builds);

    ecs_set(world, portal, Position, { 5, 1.2f, 8 });
    ecs_progress(world, 0.1f);
    index = box_portal_index(world);
    test_assert(index->builds > builds);

    int32_t at = box_portal_index_portal(index, portal);
    test_assert(at >= 0);
    test_flt(ecs_vec_get_t(&index->portals, box_portal_portal_t, at)->center[2], 8);

    /* Without the side room its opening leads from the hall to the outdoors. */
    ecs_remove_id(world, side, Sector);
    index = box_portal_index(world);
    test_assert(box_view_sector_at(world, 0, (vec3){0, 1.5f, 15}) == 0);

    at = box_portal_index_portal(index, ecs_lookup(world, "rooms.hall_side"));
    test_assert(at >= 0);
    test_int(ecs_vec_get_t(&index->portals, box_portal_portal_t, at)->back, 0);

    ecs_fini(world);
}

void Portal_parent_transform(void) {
    ecs_world_t *world = portal_test_world();
    ecs_entity_t rooms = ecs_lookup(world, "rooms");
    ecs_entity_t hall = ecs_lookup(world, "rooms.hall");

    ecs_set(world, rooms, Position, { 100, 10, 0 });
    ecs_progress(world, 0.1f);

    test_assert(box_view_sector_at(world, 0, (vec3){0, 1.5f, 5}) == 0);
    test_assert(box_view_sector_at(world, 0, (vec3){100, 11.5f, 5}) == hall);

    const box_portal_index_t *index = box_portal_index(world);
    int32_t at = box_portal_index_portal(index, ecs_lookup(world, "rooms.hall_store"));
    test_assert(at >= 0);

    const box_portal_portal_t *p = ecs_vec_get_t(&index->portals, box_portal_portal_t, at);
    test_flt(p->center[0], 105);
    test_flt(p->center[1], 11.2f);
    test_int(p->front, portal_test_sector(world, "rooms.hall"));
    test_int(p->back, portal_test_sector(world, "rooms.store"));

    ecs_fini(world);
}
