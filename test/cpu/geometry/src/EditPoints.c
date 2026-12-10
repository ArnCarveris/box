#include <box.h>
#include <bake_test.h>
#include <math.h>

void EditPoints_template_plan_points(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "plan", "using box.geometry\nusing box.transform\n"
        "template House {\n"
        "  prop footprint: PlanPoint[] = [{0, 0}, {1, 0}, {1, 1}]\n"
        "  prop height: f32 = 3\n"
        "}\n"
        "House h(footprint: [{-3, 3}, {3, 3}, {3, -7}, {-3, -7}])\n"
        "const pts = edit_points(h, false)\n"
        "const third = pts[2]\n"
        "out { Position: {pts.count(), third.point.x, third.point.z} }\n"
        "idx { Position: {third.index, third.count, third.point.y} }\n", NULL) == 0);
    const Position *out = ecs_get(world, ecs_lookup(world, "out"), Position);
    test_assert(out->x == 4 && out->y == 3 && out->z == -7);
    const Position *idx = ecs_get(world, ecs_lookup(world, "idx"), Position);
    test_assert(idx->x == 2 && idx->y == 4 && idx->z == 0);
    ecs_fini(world);
}

void EditPoints_path_points(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "plan", "using box.geometry\nusing box.transform\n"
        "p { Path2D: {start: {1, 2}, segments: [{kind: Line, end: {5, 6}}]} }\n"
        "const xz = edit_points(p, true)\n"
        "const xy = edit_points(p, false)\n"
        "a { Position: {xz.count(), xz[1].point.x, xz[1].point.z} }\n"
        "b { Position: {xy[1].point.y, xy[1].point.z, xz[1].point.y} }\n", NULL) == 0);
    const Position *a = ecs_get(world, ecs_lookup(world, "a"), Position);
    test_assert(a->x == 2 && a->y == 5 && a->z == 6);
    const Position *b = ecs_get(world, ecs_lookup(world, "b"), Position);
    test_assert(b->x == 6 && b->y == 0 && b->z == 0);
    ecs_fini(world);
}

void EditPoints_insert_remove_plan(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "plan", "using box.geometry\n"
        "template House { prop footprint: PlanPoint[] = [] }\n"
        "House h(footprint: [{0, 0}, {4, 0}, {4, 4}, {0, 4}])\n"
        "House t(footprint: [{0, 0}, {4, 0}, {4, 4}])\n"
        "ins { EditPointsChange: edit_points_insert(h, House, \"footprint\", 4) }\n"
        "rm { EditPointsChange: edit_points_remove(h, House, \"footprint\", 1) }\n"
        "keep { EditPointsChange: edit_points_remove(t, House, \"footprint\", 1) }\n"
        "bad { EditPointsChange: edit_points_insert(h, House, \"footprint\", 9) }\n",
        NULL) == 0);
    const EditPointsChange *ins = ecs_get(world, ecs_lookup(world, "ins"), EditPointsChange);
    test_str(ins->member, "footprint");
    test_str(ins->value, "[{x: 0, z: 0}, {x: 4, z: 0}, {x: 4, z: 4}, {x: 0, z: 4}, "
        "{x: 0, z: 2}]");
    const EditPointsChange *rm = ecs_get(world, ecs_lookup(world, "rm"), EditPointsChange);
    test_str(rm->member, "footprint");
    test_str(rm->value, "[{x: 0, z: 0}, {x: 4, z: 4}, {x: 0, z: 4}]");
    test_assert(ecs_get(world, ecs_lookup(world, "keep"), EditPointsChange)->member == NULL);
    test_assert(ecs_get(world, ecs_lookup(world, "bad"), EditPointsChange)->member == NULL);
    ecs_fini(world);
}

void EditPoints_insert_remove_path(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "plan", "using box.geometry\n"
        "p { Path3D: {start: {0, 0, 0}, segments: [{kind: Line, end: {4, 0, 0}}, "
        "{kind: Line, end: {4, 0, 4}}]} }\n"
        "q { Path2D: {start: {0, 0}, closed: true, segments: [{kind: Line, end: {4, 0}}, "
        "{kind: Line, end: {4, 4}}]} }\n"
        "ins { EditPointsChange: edit_points_insert(p, Path3D, \"\", 2) }\n"
        "rm { EditPointsChange: edit_points_remove(p, Path3D, \"\", 0) }\n"
        "close { EditPointsChange: edit_points_insert(q, Path2D, \"\", 3) }\n"
        "keep { EditPointsChange: edit_points_remove(q, Path2D, \"\", 1) }\n", NULL) == 0);
    const EditPointsChange *ins = ecs_get(world, ecs_lookup(world, "ins"), EditPointsChange);
    test_str(ins->member, "");
    Path3D p = {0};
    ecs_vec_init_t(NULL, &p.segments, PathSegment3D, 0);
    test_assert(ecs_expr_run(world, ins->value, &(ecs_value_t){ecs_id(Path3D), &p}, NULL) != NULL);
    test_int(ecs_vec_count(&p.segments), 3);
    float *mid = ecs_vec_get_t(&p.segments, PathSegment3D, 1)->end;
    test_assert(fabsf(mid[0] - 4) < 0.001f && fabsf(mid[2] - 2) < 0.001f);
    ecs_vec_fini_t(NULL, &p.segments, PathSegment3D);
    const EditPointsChange *rm = ecs_get(world, ecs_lookup(world, "rm"), EditPointsChange);
    Path3D r = {0};
    ecs_vec_init_t(NULL, &r.segments, PathSegment3D, 0);
    test_assert(ecs_expr_run(world, rm->value, &(ecs_value_t){ecs_id(Path3D), &r}, NULL) != NULL);
    test_assert(r.start[0] == 4 && ecs_vec_count(&r.segments) == 1);
    ecs_vec_fini_t(NULL, &r.segments, PathSegment3D);
    const EditPointsChange *c = ecs_get(world, ecs_lookup(world, "close"), EditPointsChange);
    Path2D q = {0};
    ecs_vec_init_t(NULL, &q.segments, PathSegment2D, 0);
    test_assert(ecs_expr_run(world, c->value, &(ecs_value_t){ecs_id(Path2D), &q}, NULL) != NULL);
    test_int(ecs_vec_count(&q.segments), 3);
    float *end = ecs_vec_get_t(&q.segments, PathSegment2D, 2)->end;
    test_assert(fabsf(end[0] - 2) < 0.001f && fabsf(end[1] - 2) < 0.001f);
    ecs_vec_fini_t(NULL, &q.segments, PathSegment2D);
    test_assert(ecs_get(world, ecs_lookup(world, "keep"), EditPointsChange)->member == NULL);
    ecs_fini(world);
}
