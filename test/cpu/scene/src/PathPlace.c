/**
 * @file PathPlace.c
 * @brief PathPlace: items at a spacing and fitted between the points, joints turned to the
 * bisector at corners of 15 to 90 degrees, closed paths facing out, prefabs at chosen points,
 * jitter, Path2D in XZ, instances that follow the path and keep their overrides, and placement
 * on a synthetic Terrain, per instance and stepped with a skirt.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "texture.h"
#include "terrain.h"

/** Store the heights of a plane rising along X in the query tiles of a terrain.
 *
 * @param world The world
 * @param terrain The terrain
 * @param slope Meters the plane rises per meter
 * @param all Store all tiles, else only those without heights
 */
static void pp_fill(
    ecs_world_t *world,
    ecs_entity_t terrain,
    double slope,
    bool all)
{
    int32_t count, i, x, z;
    box_texture_copy_t copy;
    box_terrain_query_tile_t *const *tiles = box_terrain_query_tiles(world, terrain, &count);
    for (i = 0; i < count; i ++) {
        const box_terrain_query_tile_t *t = tiles[i];
        int32_t n = t->texels;
        if (!all && box_texture_readback(world, t->heights, &copy)) {
            continue;
        }

        float *data = ecs_os_calloc_n(float, n * n);
        for (z = 0; z < n; z ++) {
            for (x = 0; x < n; x ++) {
                data[z * n + x] = (float)(slope * (t->window[0] +
                    (double)x * t->window[2] / (double)(n - 1)));
            }
        }

        box_textures_t *textures = box_textures_get(world);
        box_texture_readback_store(textures, box_texture_readback_get(textures, t->heights),
            data, n, n, ReadbackR32Float, 1, 0);
    }
}

static const char *pp_prefabs =
    "using box.geometry\nusing box.world\nusing box.transform\n"
    "prefab Post {}\nprefab Lamp {}\nprefab Wall12 {}\nprefab Wall6 {}\nprefab Wall3 {}\n"
    "prefab Joint {}\nprefab Tower {}\nprefab Skirt {}\n";

static ecs_entity_t pp_child(
    ecs_world_t *world,
    ecs_entity_t parent,
    const char *name)
{
    ecs_entity_t result = ecs_lookup_child(world, parent, name);
    test_assert(result != 0);
    return result;
}

void PathPlace_spacing_open(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "prefabs", pp_prefabs, NULL) == 0);
    test_assert(ecs_script_run(world, "scene", "using box.geometry\nusing box.world\n"
        "fence {\n"
        "  Path3D: {start: {0, 0, 0}, segments: [{kind: Line, end: {10, 0, 0}}]}\n"
        "  PathPlace: {items: [{Post}], spacing: 2.5}\n"
        "}", NULL) == 0);
    ecs_entity_t fence = ecs_lookup(world, "fence");
    ecs_progress(world, 0);
    const PathPlaceStatus *st = ecs_get(world, fence, PathPlaceStatus);
    test_int(st->instances, 5);
    test_int(st->items, 5);
    test_assert(fabsf(st->length - 10) < 0.001f);
    for (int i = 0; i < 5; i ++) {
        char name[16];
        snprintf(name, sizeof(name), "item_%d", i);
        ecs_entity_t c = pp_child(world, fence, name);
        test_assert(ecs_has_pair(world, c, EcsIsA, ecs_lookup(world, "Post")));
        test_assert(ecs_has(world, c, PathPlaced));
        const Position *p = ecs_get(world, c, Position);
        test_assert(fabs(p->x - 2.5 * i) < 0.001 && fabs(p->z) < 0.001);
        test_assert(fabsf(ecs_get(world, c, Rotation)->y) < 0.001f);
    }

    ecs_fini(world);
}

void PathPlace_spacing_closed(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "prefabs", pp_prefabs, NULL) == 0);
    test_assert(ecs_script_run(world, "scene", "using box.geometry\nusing box.world\n"
        "ring {\n"
        "  Path3D: {start: {0, 0, 0}, closed: true, segments: [{kind: Line, end: {10, 0, 0}},"
        " {kind: Line, end: {10, 0, 10}}, {kind: Line, end: {0, 0, 10}}]}\n"
        "  PathPlace: {items: [{Lamp, 0, 1}, {Post, 0, 3}], spacing: 3, seed: 4}\n"
        "}", NULL) == 0);
    ecs_entity_t ring = ecs_lookup(world, "ring");
    ecs_progress(world, 0);
    test_int(ecs_get(world, ring, PathPlaceStatus)->items, 13);
    const Position *p0 = ecs_get(world, pp_child(world, ring, "item_0"), Position);
    const Position *p1 = ecs_get(world, pp_child(world, ring, "item_1"), Position);
    test_assert(fabs(p0->x) < 0.001 && fabs(p1->x - 40.0 / 13.0) < 0.001);
    int32_t lamps = 0, posts = 0;
    for (int i = 0; i < 13; i ++) {
        char name[16];
        snprintf(name, sizeof(name), "item_%d", i);
        ecs_entity_t c = pp_child(world, ring, name);
        lamps += ecs_has_pair(world, c, EcsIsA, ecs_lookup(world, "Lamp"));
        posts += ecs_has_pair(world, c, EcsIsA, ecs_lookup(world, "Post"));
    }

    test_int(lamps + posts, 13);
    test_assert(posts > lamps);
    ecs_fini(world);
}

void PathPlace_fit_segments(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "prefabs", pp_prefabs, NULL) == 0);
    test_assert(ecs_script_run(world, "scene", "using box.geometry\nusing box.world\n"
        "wall {\n"
        "  Path3D: {start: {0, 0, 0}, segments: [{kind: Line, end: {12, 0, 0}},"
        " {kind: Line, end: {12, 0, 10}}]}\n"
        "  PathPlace: {mode: PathPlaceFit, items: [{Wall12, 12}, {Wall6, 6}, {Wall3, 3}],"
        " joint: Joint, side: PathSideRight}\n"
        "}", NULL) == 0);
    ecs_entity_t wall = ecs_lookup(world, "wall");
    ecs_progress(world, 0);
    const PathPlaceStatus *st = ecs_get(world, wall, PathPlaceStatus);
    test_int(st->items, 3);
    test_int(st->points, 1);
    ecs_entity_t a = pp_child(world, wall, "item_0_0");
    test_assert(ecs_has_pair(world, a, EcsIsA, ecs_lookup(world, "Wall12")));
    test_assert(fabs(ecs_get(world, a, Position)->x - 6) < 0.001);
    test_assert(fabsf(ecs_get(world, a, Scale)->x - 1) < 0.001f);
    ecs_entity_t b = pp_child(world, wall, "item_1_0");
    ecs_entity_t c = pp_child(world, wall, "item_1_1");
    test_assert(ecs_has_pair(world, b, EcsIsA, ecs_lookup(world, "Wall6")));
    test_assert(ecs_has_pair(world, c, EcsIsA, ecs_lookup(world, "Wall3")));
    float s = 10.0f / 9.0f;
    test_assert(fabsf(ecs_get(world, b, Scale)->x - s) < 0.001f);
    test_assert(fabs(ecs_get(world, b, Position)->z - 3 * s) < 0.001);
    test_assert(fabs(ecs_get(world, c, Position)->z - (6 + 1.5) * s) < 0.001);
    test_assert(fabsf(ecs_get(world, b, Rotation)->y + GLM_PI_2f) < 0.001f);
    ecs_entity_t j = pp_child(world, wall, "point_1");
    test_assert(ecs_has_pair(world, j, EcsIsA, ecs_lookup(world, "Joint")));
    test_assert(fabs(ecs_get(world, j, Position)->x - 12) < 0.001);
    test_assert(fabsf(ecs_get(world, j, Rotation)->y + GLM_PI_4f) < 0.001f);
    test_assert(ecs_lookup_child(world, wall, "point_0") == 0);
    ecs_fini(world);
}

void PathPlace_corners(void) {
    float angles[] = {15, 30, 45, 60, 90};
    for (int k = 0; k < 5; k ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        test_assert(ecs_script_run(world, "prefabs", pp_prefabs, NULL) == 0);
        float a = glm_rad(angles[k]);
        char code[1024];
        snprintf(code, sizeof(code), "using box.geometry\nusing box.world\n"
            "wall {\n"
            "  Path3D: {start: {0, 0, 0}, segments: [{kind: Line, end: {6, 0, 0}},"
            " {kind: Line, end: {%f, 0, %f}}]}\n"
            "  PathPlace: {mode: PathPlaceFit, items: [{Wall6, 6}], joint: Joint,"
            " side: PathSideRight}\n"
            "}", 6 + 6 * cos(a), 6 * sin(a));
        test_assert(ecs_script_run(world, "scene", code, NULL) == 0);
        ecs_entity_t wall = ecs_lookup(world, "wall");
        ecs_progress(world, 0);
        test_int(ecs_get(world, wall, PathPlaceStatus)->items, 2);
        const Rotation *r = ecs_get(world, pp_child(world, wall, "item_1_0"), Rotation);
        test_assert(fabsf(r->y + a) < 0.001f);
        const Position *p = ecs_get(world, pp_child(world, wall, "item_1_0"), Position);
        test_assert(fabs(p->x - (6 + 3 * cos(a))) < 0.001 && fabs(p->z - 3 * sin(a)) < 0.001);
        test_assert(fabsf(ecs_get(world, pp_child(world, wall, "item_1_0"), Scale)->x - 1) <
            0.001f);
        const Rotation *j = ecs_get(world, pp_child(world, wall, "point_1"), Rotation);
        test_assert(fabsf(j->y + a / 2) < 0.001f);
        ecs_fini(world);
    }
}

void PathPlace_closed_faces_outside(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "prefabs", pp_prefabs, NULL) == 0);
    test_assert(ecs_script_run(world, "scene", "using box.geometry\nusing box.world\n"
        "wall {\n"
        "  Path3D: {start: {0, 0, 0}, closed: true, segments: [{kind: Line, end: {12, 0, 0}},"
        " {kind: Line, end: {18, 0, 9}}, {kind: Line, end: {6, 0, 15}},"
        " {kind: Line, end: {-3, 0, 6}}]}\n"
        "  PathPlace: {mode: PathPlaceFit, items: [{Wall6, 6}, {Wall3, 3}], joint: Joint}\n"
        "}", NULL) == 0);
    ecs_entity_t wall = ecs_lookup(world, "wall");
    ecs_progress(world, 0);
    const PathPlaceStatus *st = ecs_get(world, wall, PathPlaceStatus);
    test_int(st->points, 5);
    test_assert(st->items >= 10);
    int32_t count;
    const ecs_entity_t *inst = box_path_place_instances(world, wall, &count);
    test_int(count, st->instances);
    for (int i = 0; i < count; i ++) {
        const Position *p = ecs_get(world, inst[i], Position);
        const Rotation *r = ecs_get(world, inst[i], Rotation);
        double ox = sin(r->y), oz = cos(r->y);
        double cx = 6.6 - p->x, cz = 6.0 - p->z;
        test_assert(ox * cx + oz * cz < 0);
    }

    ecs_fini(world);
}

void PathPlace_at_points(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "prefabs", pp_prefabs, NULL) == 0);
    test_assert(ecs_script_run(world, "scene", "using box.geometry\nusing box.world\n"
        "wall {\n"
        "  Path3D: {start: {0, 0, 0}, segments: [{kind: Line, end: {14, 0, 0}},"
        " {kind: Line, end: {26, 0, 0}}]}\n"
        "  PathPlace: {mode: PathPlaceFit, items: [{Wall12, 12}, {Wall6, 6}], joint: Joint,"
        " at: [{0, Tower}, {-1, Tower}], clearance: 1}\n"
        "}", NULL) == 0);
    ecs_entity_t wall = ecs_lookup(world, "wall");
    ecs_progress(world, 0);
    ecs_entity_t tower = ecs_lookup(world, "Tower");
    test_assert(ecs_has_pair(world, pp_child(world, wall, "point_0"), EcsIsA, tower));
    test_assert(ecs_has_pair(world, pp_child(world, wall, "point_2"), EcsIsA, tower));
    test_assert(ecs_has_pair(world, pp_child(world, wall, "point_1"), EcsIsA,
        ecs_lookup(world, "Joint")));
    ecs_entity_t a = pp_child(world, wall, "item_0_0");
    test_assert(fabs(ecs_get(world, a, Position)->x - 7.5) < 0.001);
    test_assert(fabsf(ecs_get(world, a, Scale)->x - 13.0f / 12.0f) < 0.001f);
    ecs_entity_t b = pp_child(world, wall, "item_1_0");
    test_assert(fabsf(ecs_get(world, b, Scale)->x - 11.0f / 12.0f) < 0.001f);
    test_assert(fabs(ecs_get(world, b, Position)->x - (14 + 2.75)) < 0.001);
    ecs_fini(world);
}

void PathPlace_jitter_seeded(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "prefabs", pp_prefabs, NULL) == 0);
    test_assert(ecs_script_run(world, "scene", "using box.geometry\nusing box.world\n"
        "path { Path3D: {start: {0, 0, 0}, segments: [{kind: Line, end: {20, 0, 0}}]} }\n"
        "a { PathPlace: {path: path, items: [{Lamp}], spacing: 4, jitter_yaw: 20,"
        " jitter_offset: 0.5, scale_min: 0.8, scale_max: 1.2, seed: 1} }\n"
        "b { PathPlace: {path: path, items: [{Lamp}], spacing: 4, jitter_yaw: 20,"
        " jitter_offset: 0.5, scale_min: 0.8, scale_max: 1.2, seed: 1} }\n"
        "c { PathPlace: {path: path, items: [{Lamp}], spacing: 4, jitter_yaw: 20,"
        " jitter_offset: 0.5, scale_min: 0.8, scale_max: 1.2, seed: 2} }\n", NULL) == 0);
    ecs_progress(world, 0);
    ecs_entity_t a = ecs_lookup(world, "a"), b = ecs_lookup(world, "b");
    ecs_entity_t c = ecs_lookup(world, "c");
    int32_t differ = 0;
    for (int i = 0; i < 6; i ++) {
        char name[16];
        snprintf(name, sizeof(name), "item_%d", i);
        const Position *pa = ecs_get(world, pp_child(world, a, name), Position);
        const Position *pb = ecs_get(world, pp_child(world, b, name), Position);
        const Position *pc = ecs_get(world, pp_child(world, c, name), Position);
        const Rotation *ra = ecs_get(world, pp_child(world, a, name), Rotation);
        const Scale *sa = ecs_get(world, pp_child(world, a, name), Scale);
        test_assert(pa->x == pb->x && pa->z == pb->z);
        test_assert(fabs(pa->x - 4 * i) <= 0.5 && fabs(pa->z) <= 0.5);
        test_assert(fabsf(ra->y) <= glm_rad(20) + 0.001f);
        test_assert(sa->x >= 0.8f && sa->x <= 1.2f && sa->x == sa->y);
        differ += pa->x != pc->x;
    }

    test_assert(differ > 0);
    ecs_fini(world);
}

void PathPlace_path2d_xz(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "prefabs", pp_prefabs, NULL) == 0);
    test_assert(ecs_script_run(world, "scene", "using box.geometry\nusing box.world\n"
        "row {\n"
        "  Path2D: {start: {0, 0}, segments: [{kind: Line, end: {0, 8}}]}\n"
        "  PathPlace: {items: [{Post}], spacing: 4, offset: {0, 0.5, 2}}\n"
        "}", NULL) == 0);
    ecs_entity_t row = ecs_lookup(world, "row");
    ecs_progress(world, 0);
    test_int(ecs_get(world, row, PathPlaceStatus)->items, 3);
    const Position *p = ecs_get(world, pp_child(world, row, "item_1"), Position);
    test_assert(fabs(p->x + 2) < 0.001 && fabs(p->y - 0.5) < 0.001 && fabs(p->z - 4) < 0.001);
    test_assert(fabsf(ecs_get(world, pp_child(world, row, "item_1"), Rotation)->y +
        GLM_PI_2f) < 0.001f);
    ecs_fini(world);
}

void PathPlace_follows_path_and_keeps_overrides(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ECS_TAG(world, Mossy);
    test_assert(ecs_script_run(world, "prefabs", pp_prefabs, NULL) == 0);
    test_assert(ecs_script(world, {
        .entity = ecs_entity(world, { .name = "scene" }),
        .code = "using box.geometry\nusing box.world\n"
            "wall {\n"
            "  Path3D: {start: {0, 0, 0}, segments: [{kind: Line, end: {6, 0, 0}},"
            " {kind: Line, end: {6, 0, 6}}]}\n"
            "  PathPlace: {mode: PathPlaceFit, items: [{Wall6, 6}], joint: Joint}\n"
            "  item_1_0 { Mossy }\n"
            "}"
    }) != 0);
    ecs_entity_t wall = ecs_lookup(world, "wall");
    ecs_progress(world, 0);
    ecs_entity_t a = pp_child(world, wall, "item_0_0");
    ecs_entity_t b = pp_child(world, wall, "item_1_0");
    test_assert(ecs_has(world, b, Mossy));
    test_assert(ecs_has_pair(world, b, EcsIsA, ecs_lookup(world, "Wall6")));
    ecs_add(world, a, Mossy);
    test_int(ecs_get(world, wall, PathPlaceStatus)->evaluations, 1);
    ecs_progress(world, 0);
    test_int(ecs_get(world, wall, PathPlaceStatus)->evaluations, 1);

    Path3D *path = ecs_get_mut(world, wall, Path3D);
    ecs_vec_get_t(&path->segments, PathSegment3D, 1)->end[0] = 10.2426407f;
    ecs_vec_get_t(&path->segments, PathSegment3D, 1)->end[2] = 4.2426407f;
    ecs_modified(world, wall, Path3D);
    ecs_progress(world, 0);
    test_int(ecs_get(world, wall, PathPlaceStatus)->evaluations, 2);
    test_assert(pp_child(world, wall, "item_0_0") == a);
    test_assert(pp_child(world, wall, "item_1_0") == b);
    test_assert(ecs_has(world, a, Mossy) && ecs_has(world, b, Mossy));
    test_assert(fabs(ecs_get(world, b, Position)->x - 8.1213203) < 0.001);
    test_assert(fabsf(ecs_get(world, b, Rotation)->y + GLM_PI_4f) < 0.001f);

    path = ecs_get_mut(world, wall, Path3D);
    ecs_vec_remove_last(&path->segments);
    ecs_modified(world, wall, Path3D);
    ecs_progress(world, 0);
    test_assert(ecs_is_alive(world, b));
    test_assert(!ecs_has_pair(world, b, EcsIsA, EcsWildcard));
    test_assert(ecs_lookup_child(world, wall, "point_1") == 0);

    ecs_remove(world, wall, PathPlace);
    test_assert(!ecs_is_alive(world, a));
    ecs_fini(world);
}

void PathPlace_follows_prefab_changes(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t kit = ecs_entity(world, { .name = "kit" });
    test_assert(ecs_script(world, {
        .entity = kit,
        .code = "using box.material\n"
            "tex_a {}\ntex_b {}\n"
            "@tree ChildOf\nprefab Wall {\n"
            "  body { Rgb: {128, 128, 128}\n PbrTextures: {albedo: tex_a} }\n"
            "}\n"
    }) != 0);
    test_assert(ecs_script_run(world, "scene", "using box.geometry\nusing box.world\n"
        "wall {\n"
        "  Path3D: {start: {0, 0, 0}, segments: [{kind: Line, end: {4, 0, 0}}]}\n"
        "  PathPlace: {items: [{Wall}], spacing: 2}\n"
        "}", NULL) == 0);
    ecs_entity_t wall = ecs_lookup(world, "wall");
    ecs_entity_t tex_a = ecs_lookup(world, "tex_a");
    ecs_entity_t tex_b = ecs_lookup(world, "tex_b");
    ecs_progress(world, 0);
    ecs_entity_t a = pp_child(world, pp_child(world, wall, "item_0"), "body");
    ecs_entity_t b = pp_child(world, pp_child(world, wall, "item_1"), "body");
    test_assert(ecs_get(world, a, PbrTextures)->albedo == tex_a);
    ecs_set(world, b, Rgb, {255, 0, 0});

    test_assert(ecs_script_update(world, kit, 0,
        "using box.material\n"
        "tex_a {}\ntex_b {}\n"
        "@tree ChildOf\nprefab Wall {\n"
        "  body { Rgb: {64, 64, 64}\n PbrTextures: {albedo: tex_b} }\n"
        "}\n") == 0);
    ecs_progress(world, 0);
    test_assert(pp_child(world, pp_child(world, wall, "item_0"), "body") == a);
    test_assert(ecs_get(world, a, PbrTextures)->albedo == tex_b);
    test_assert(ecs_get(world, b, PbrTextures)->albedo == tex_b);
    test_int(ecs_get(world, a, Rgb)->r, 64);
    test_int(ecs_get(world, b, Rgb)->r, 255);
    test_int(ecs_get(world, b, Rgb)->g, 0);

    ecs_entity_t wall_prefab = ecs_lookup(world, "Wall");
    ecs_set(world, pp_child(world, wall_prefab, "body"), PbrTextures, {.albedo = tex_a});
    ecs_progress(world, 0);
    test_assert(ecs_get(world, a, PbrTextures)->albedo == tex_a);
    test_assert(ecs_get(world, b, PbrTextures)->albedo == tex_a);
    ecs_fini(world);
}

void PathPlace_invalid_path(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "prefabs", pp_prefabs, NULL) == 0);
    test_assert(ecs_script_run(world, "scene", "using box.world\n"
        "row { PathPlace: {items: [{Post}]} }", NULL) == 0);
    ecs_entity_t row = ecs_lookup(world, "row");
    ecs_progress(world, 0);
    test_assert(ecs_get(world, row, PathPlaceStatus)->invalid);
    test_int(ecs_get(world, row, PathPlaceStatus)->instances, 0);
    ecs_fini(world);
}

void PathPlace_ground_each(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "prefabs", pp_prefabs, NULL) == 0);
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {0, 10, 0});
    ecs_add_id(world, focus, WorldFocus);
    ecs_entity_t node = ecs_new(world);
    ecs_set(world, node, TexConstant, {.value = {0, 0, 0, 0}});
    ecs_entity_t terrain = ecs_entity(world, { .name = "hills" });
    ecs_set(world, terrain, Terrain, {.height = node, .tile_size = 16, .resolution = 17,
        .levels = 2, .budget = 1000, .query_spacing = 0.5f, .query_radius = 40});
    test_assert(ecs_script_run(world, "scene", "using box.geometry\nusing box.world\n"
        "using box.transform\n"
        "fence {\n"
        "  Position: {2, 0, 0}\n"
        "  Path3D: {start: {0, 0, 0}, segments: [{kind: Line, end: {8, 0, 0}}]}\n"
        "  PathPlace: {items: [{Post, 2}], spacing: 4, ground: hills, ground_mode: PathGroundEach,"
        " sink: 0.1, level: false}\n"
        "}", NULL) == 0);
    ecs_entity_t fence = ecs_lookup(world, "fence");
    ecs_progress(world, 0);
    test_assert(ecs_get(world, fence, PathPlaceStatus)->waiting);
    for (int i = 0; i < 6; i ++) {
        pp_fill(world, terrain, 0.25, false);
        ecs_progress(world, 0);
    }

    const PathPlaceStatus *st = ecs_get(world, fence, PathPlaceStatus);
    test_assert(!st->waiting);
    test_int(st->items, 3);
    for (int i = 0; i < 3; i ++) {
        char name[16];
        snprintf(name, sizeof(name), "item_%d", i);
        ecs_entity_t c = pp_child(world, fence, name);
        const Position *p = ecs_get(world, c, Position);
        test_assert(fabs(p->y - (0.25 * (2 + 4 * i) - 0.1)) < 0.01);
        test_assert(fabsf(ecs_get(world, c, Rotation)->z - atanf(0.25f)) < 0.01f);
    }

    ecs_fini(world);
}

void PathPlace_ground_stepped(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "prefabs", pp_prefabs, NULL) == 0);
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {0, 10, 0});
    ecs_add_id(world, focus, WorldFocus);
    ecs_entity_t node = ecs_new(world);
    ecs_set(world, node, TexConstant, {.value = {0, 0, 0, 0}});
    ecs_entity_t terrain = ecs_entity(world, { .name = "hills" });
    ecs_set(world, terrain, Terrain, {.height = node, .tile_size = 16, .resolution = 17,
        .levels = 2, .budget = 1000, .query_spacing = 0.5f, .query_radius = 40});
    test_assert(ecs_script_run(world, "scene", "using box.geometry\nusing box.world\n"
        "wall {\n"
        "  Path3D: {start: {0, 0, 0}, segments: [{kind: Line, end: {12, 0, 0}}]}\n"
        "  PathPlace: {mode: PathPlaceFit, items: [{Wall6, 6}], at: [{0, Tower}],"
        " ground: hills, ground_mode: PathGroundStepped, skirt: Skirt}\n"
        "}", NULL) == 0);
    ecs_entity_t wall = ecs_lookup(world, "wall");
    for (int i = 0; i < 6; i ++) {
        pp_fill(world, terrain, 0.25, false);
        ecs_progress(world, 0);
    }

    const PathPlaceStatus *st = ecs_get(world, wall, PathPlaceStatus);
    test_int(st->items, 2);
    test_int(st->skirts, 2);
    test_int(st->points, 1);
    const Position *a = ecs_get(world, pp_child(world, wall, "item_0_0"), Position);
    const Position *b = ecs_get(world, pp_child(world, wall, "item_0_1"), Position);
    test_assert(fabs(a->y - 1.5) < 0.01 && fabs(b->y - 3.0) < 0.01);
    test_assert(fabsf(ecs_get(world, pp_child(world, wall, "item_0_1"), Rotation)->z) <
        0.0001f);
    ecs_entity_t skirt = pp_child(world, wall, "skirt_0_1");
    test_assert(ecs_has_pair(world, skirt, EcsIsA, ecs_lookup(world, "Skirt")));
    test_assert(fabs(ecs_get(world, skirt, Position)->y - 3.0) < 0.01);
    test_assert(fabsf(ecs_get(world, skirt, Scale)->y - 1.5f) < 0.01f);
    test_assert(fabsf(ecs_get(world, skirt, Scale)->x - 6) < 0.01f);
    test_assert(fabs(ecs_get(world, pp_child(world, wall, "point_0"), Position)->y) < 0.01);
    ecs_fini(world);
}

void PathPlace_ground_follows_terrain(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "prefabs", pp_prefabs, NULL) == 0);
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {0, 10, 0});
    ecs_add_id(world, focus, WorldFocus);
    ecs_entity_t node = ecs_new(world);
    ecs_set(world, node, TexConstant, {.value = {0, 0, 0, 0}});
    ecs_entity_t terrain = ecs_entity(world, { .name = "hills" });
    ecs_set(world, terrain, Terrain, {.height = node, .tile_size = 16, .resolution = 17,
        .levels = 2, .budget = 1000, .query_spacing = 0.5f, .query_radius = 40});
    test_assert(ecs_script_run(world, "scene", "using box.geometry\nusing box.world\n"
        "fence {\n"
        "  Path3D: {start: {0, 0, 0}, segments: [{kind: Line, end: {8, 0, 0}}]}\n"
        "  PathPlace: {items: [{Post}], spacing: 4, ground: hills, ground_mode: PathGroundEach}\n"
        "}", NULL) == 0);
    ecs_entity_t fence = ecs_lookup(world, "fence");
    for (int i = 0; i < 6; i ++) {
        pp_fill(world, terrain, 0.25, false);
        ecs_progress(world, 0);
    }

    ecs_entity_t post = pp_child(world, fence, "item_2");
    test_assert(fabs(ecs_get(world, post, Position)->y - 2) < 0.01);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_assert(pp_child(world, fence, "item_2") == post);

    pp_fill(world, terrain, 0.5, true);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_assert(pp_child(world, fence, "item_2") == post);
    test_assert(fabs(ecs_get(world, post, Position)->y - 4) < 0.01);
    ecs_fini(world);
}
