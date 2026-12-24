/**
 * @file PortalShape.c
 * @brief Tests of the outline a sector without a shape gets from its floor, with the sectors of
 * test/assets/portal/floors.flecs.
 */

#include "portal_test.h"

/** Create a world with the sectors of test/assets/portal/floors.flecs and run a frame.
 *
 * @return The world
 */
static ecs_world_t* shape_test_world(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    char *path = box_app_locate("test/assets/portal/floors.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_progress(world, 0.1f);

    return world;
}

/** Get the shape of a sector.
 *
 * @param world The world
 * @param name Path of the sector
 * @return Its shape
 */
static const ecs_vec_t* shape_test_of(
    ecs_world_t *world,
    const char *name)
{
    ecs_entity_t e = ecs_lookup(world, name);
    test_assert(e != 0);

    const AreaVolume *volume = ecs_get(world, e, AreaVolume);
    test_assert(volume != NULL);

    return &volume->shape;
}

/** Test that the shape of a sector is an outline, from any of its corners and in either winding.
 *
 * @param world The world
 * @param name Path of the sector
 * @param expect The corners of the outline in order
 * @param count Their count
 */
static void shape_test_expect(
    ecs_world_t *world,
    const char *name,
    const vec2 *expect,
    int32_t count)
{
    const ecs_vec_t *shape = shape_test_of(world, name);
    const vec2 *p = ecs_vec_first_t(shape, vec2);
    int32_t start, k;
    bool found = false;

    test_int(ecs_vec_count(shape), count);

    for (start = 0; start < count && !found; start ++) {
        bool forward = true, backward = true;

        for (k = 0; k < count; k ++) {
            const float *f = p[(start + k) % count];
            const float *b = p[(start - k + count) % count];

            forward = forward &&
                fabsf(f[0] - expect[k][0]) < 1e-3f && fabsf(f[1] - expect[k][1]) < 1e-3f;
            backward = backward &&
                fabsf(b[0] - expect[k][0]) < 1e-3f && fabsf(b[1] - expect[k][1]) < 1e-3f;
        }

        found = forward || backward;
    }

    test_assert(found);
}

void PortalShape_union_of_floors(void) {
    // An L of two floor quads; the ceiling, which faces down, is not floor
    ecs_world_t *world = shape_test_world();
    const vec2 ell[] = { {-1.5f, 0}, {1.5f, 0}, {1.5f, 9}, {16, 9}, {16, 12}, {-1.5f, 12} };

    shape_test_expect(world, "floors.ell", ell, 6);

    ecs_fini(world);
}

void PortalShape_hole_filled(void) {
    // The hatch in the floor is filled; the sill above the floor is not floor
    ecs_world_t *world = shape_test_world();
    const vec2 hatch[] = { {28, 0}, {32, 0}, {32, 6}, {28, 6} };

    shape_test_expect(world, "floors.hatch", hatch, 4);

    ecs_fini(world);
}

void PortalShape_in_own_sector(void) {
    // The shape is in the sector's own frame, and the sector's transform places it in the world
    ecs_world_t *world = shape_test_world();
    ecs_entity_t e = ecs_lookup(world, "floors.moved");
    const vec2 moved[] = { {-2, -1}, {2, -1}, {2, 1}, {-2, 1} };

    shape_test_expect(world, "floors.moved", moved, 4);
    test_assert(box_view_sector_at(world, 0, (vec3){50, 1, 0}) == e);
    test_assert(box_view_sector_at(world, 0, (vec3){-1.8f, 1, -0.5f}) == 0);

    ecs_fini(world);
}

void PortalShape_turned_floor(void) {
    // A floor quad turned a quarter about y covers its height along x and its width along z
    ecs_world_t *world = shape_test_world();
    const vec2 turned[] = { {69, -2}, {71, -2}, {71, 2}, {69, 2} };

    shape_test_expect(world, "floors.turned", turned, 4);

    ecs_fini(world);
}

void PortalShape_given_shape_kept(void) {
    // A sector with a shape of its own keeps it
    ecs_world_t *world = shape_test_world();
    const vec2 given[] = { {80, 0}, {84, 0}, {84, 4}, {80, 4} };

    shape_test_expect(world, "floors.given", given, 4);

    ecs_fini(world);
}

void PortalShape_no_floor(void) {
    // A sector without a floor gets no shape
    ecs_world_t *world = shape_test_world();

    test_int(ecs_vec_count(shape_test_of(world, "floors.bare")), 0);
    test_assert(box_view_sector_at(world, 0, (vec3){100, 1, 0.5f}) == 0);

    ecs_fini(world);
}

void PortalShape_split_floor(void) {
    // A sector whose floor is in parts that do not join gets no shape, and a warning
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_int(ecs_script_run(world, "split_floor",
        "using box.transform\n"
        "using box.geometry\n"
        "using box.view\n"
        "using box.portal\n"
        "split {\n"
        "  Sector\n"
        "  AreaVolume: {height: 3}\n"
        "  floor_1 { Position: {0, 0.05, 0}; Rotation: {-1.5708, 0, 0}; Quad: {2, 2} }\n"
        "  floor_2 { Position: {10, 0.05, 0}; Rotation: {-1.5708, 0, 0}; Quad: {2, 2} }\n"
        "}\n", NULL), 0);
    ecs_progress(world, 0.1f);

    test_int(ecs_vec_count(shape_test_of(world, "split")), 0);
    test_assert(box_view_sector_at(world, 0, (vec3){0, 1, 0}) == 0);

    ecs_fini(world);
}

void PortalShape_index_uses_shape(void) {
    // The index holds the derived outline: the inner corner of the L is outside it
    ecs_world_t *world = shape_test_world();
    ecs_entity_t ell = ecs_lookup(world, "floors.ell");
    ecs_entity_t hatch = ecs_lookup(world, "floors.hatch");

    test_assert(box_view_sector_at(world, 0, (vec3){10, 1, 10.5f}) == ell);
    test_assert(box_view_sector_at(world, 0, (vec3){0, 1, 4}) == ell);
    test_assert(box_view_sector_at(world, 0, (vec3){10, 1, 4}) == 0);
    test_assert(box_view_sector_at(world, 0, (vec3){30, 1, 3}) == hatch);

    ecs_fini(world);
}

void PortalShape_follows_script_update(void) {
    // A script that moves the floor of a sector gives the sector the new outline
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t script = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "floor_script" }),
        .code =
            "using box.transform\n"
            "using box.geometry\n"
            "using box.view\n"
            "using box.portal\n"
            "room {\n"
            "  Sector\n"
            "  AreaVolume: {height: 3}\n"
            "  floor { Position: {0, 0.05, 0}; Rotation: {-1.5708, 0, 0}; Quad: {4, 2} }\n"
            "}\n"
    });
    const vec2 before[] = { {-2, -1}, {2, -1}, {2, 1}, {-2, 1} };
    const vec2 after[] = { {-3, -1}, {3, -1}, {3, 1}, {-3, 1} };

    test_assert(script != 0);
    ecs_progress(world, 0.1f);
    shape_test_expect(world, "room", before, 4);

    test_int(ecs_script_update(world, script, 0,
        "using box.transform\n"
        "using box.geometry\n"
        "using box.view\n"
        "using box.portal\n"
        "room {\n"
        "  Sector\n"
        "  AreaVolume: {height: 3}\n"
        "  floor { Position: {0, 0.05, 0}; Rotation: {-1.5708, 0, 0}; Quad: {6, 2} }\n"
        "}\n"), 0);
    ecs_progress(world, 0.1f);
    shape_test_expect(world, "room", after, 4);

    ecs_fini(world);
}

void PortalShape_follows_script_reload(void) {
    // A reload that changes the prop of a template instance that sizes its floor, and then the
    // floor of a plain sector, gives the sectors their new outlines
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    const char *head =
        "using box.transform\n"
        "using box.geometry\n"
        "using box.view\n"
        "using box.portal\n"
        "template Room {\n"
        "  prop w: f32 = 4\n"
        "  Sector\n"
        "  AreaVolume: {height: 3}\n"
        "  floor { Position: {0, 0.05, 0}; Rotation: {-1.5708, 0, 0}; Quad: {w, 2} }\n"
        "}\n";
    char *first = flecs_asprintf("%s%s", head,
        "Room room(w: 4)\n"
        "plain {\n"
        "  Sector\n"
        "  AreaVolume: {height: 3}\n"
        "  floor { Position: {20, 0.05, 0}; Rotation: {-1.5708, 0, 0}; Quad: {2, 2} }\n"
        "}\n");
    char *second = flecs_asprintf("%s%s", head,
        "Room room(w: 6)\n"
        "plain {\n"
        "  Sector\n"
        "  AreaVolume: {height: 3}\n"
        "  floor { Position: {20, 0.05, 0}; Rotation: {-1.5708, 0, 0}; Quad: {4, 2} }\n"
        "}\n");
    const vec2 room_before[] = { {-2, -1}, {2, -1}, {2, 1}, {-2, 1} };
    const vec2 room_after[] = { {-3, -1}, {3, -1}, {3, 1}, {-3, 1} };
    const vec2 plain_before[] = { {19, -1}, {21, -1}, {21, 1}, {19, 1} };
    const vec2 plain_after[] = { {18, -1}, {22, -1}, {22, 1}, {18, 1} };

    ecs_entity_t script = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "floor_script" }),
        .code = first
    });

    test_assert(script != 0);
    ecs_progress(world, 0.1f);
    shape_test_expect(world, "room", room_before, 4);
    shape_test_expect(world, "plain", plain_before, 4);

    test_int(ecs_script_reload(world, script, second), 0);
    ecs_progress(world, 0.1f);
    shape_test_expect(world, "room", room_after, 4);
    shape_test_expect(world, "plain", plain_after, 4);

    ecs_os_free(first);
    ecs_os_free(second);
    ecs_fini(world);
}
