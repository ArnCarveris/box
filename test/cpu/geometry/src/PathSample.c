#include <box.h>
#include <bake_test.h>
#include <math.h>

void PathSample_length_point_tangent(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    test_assert(ecs_script_run(world, "path", "using box.geometry\n"
        "p { Path3D: {start: {0, 0, 0}, segments: [{kind: Line, end: {10, 0, 0}}, "
        "{kind: Line, end: {10, 0, 5}}]} }", NULL) == 0);
    ecs_entity_t p = ecs_lookup(world, "p");
    const box_path_arc_t *arc = box_path_arc_get(world, p);
    test_assert(arc != NULL && arc->valid);
    test_assert(fabsf(arc->total - 15) < 0.001f);
    test_int(arc->count, 2);
    test_assert(fabsf(arc->anchors[1] - 10) < 0.001f);
    test_assert(fabsf(arc->anchors[2] - 15) < 0.001f);
    vec3 point, tangent;
    box_path_arc_eval(arc, 12, point, tangent);
    test_assert(fabsf(point[0] - 10) < 0.001f && fabsf(point[2] - 2) < 0.001f);
    test_assert(fabsf(tangent[2] - 1) < 0.001f);
    box_path_arc_eval(arc, 4, point, tangent);
    test_assert(fabsf(point[0] - 4) < 0.001f && fabsf(tangent[0] - 1) < 0.001f);
    box_path_arc_eval(arc, 99, point, NULL);
    test_assert(fabsf(point[2] - 5) < 0.001f);
    ecs_fini(world);
}

void PathSample_closed_wraps(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    test_assert(ecs_script_run(world, "path", "using box.geometry\n"
        "p { Path3D: {start: {0, 0, 0}, closed: true, segments: [{kind: Line, "
        "end: {4, 0, 0}}, {kind: Line, end: {4, 0, 4}}, {kind: Line, "
        "end: {0, 0, 4}}]} }", NULL) == 0);
    const box_path_arc_t *arc = box_path_arc_get(world, ecs_lookup(world, "p"));
    test_assert(arc != NULL && arc->valid && arc->closed);
    test_int(arc->count, 4);
    test_assert(fabsf(arc->total - 16) < 0.001f);
    vec3 a, b;
    box_path_arc_eval(arc, 1, a, NULL);
    box_path_arc_eval(arc, 17, b, NULL);
    test_assert(glm_vec3_distance(a, b) < 0.001f);
    box_path_arc_eval(arc, -1, b, NULL);
    test_assert(fabsf(b[0]) < 0.001f && fabsf(b[2] - 1) < 0.001f);
    ecs_fini(world);
}

void PathSample_closest(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    test_assert(ecs_script_run(world, "path", "using box.geometry\n"
        "p { Path3D: {start: {0, 0, 0}, segments: [{kind: Line, end: {10, 0, 0}}, "
        "{kind: Line, end: {10, 0, 5}}]} }", NULL) == 0);
    const box_path_arc_t *arc = box_path_arc_get(world, ecs_lookup(world, "p"));
    vec3 q;
    float d = box_path_arc_closest(arc, (vec3){3, 5, -1}, q);
    test_assert(fabsf(d - 3) < 0.001f);
    test_assert(fabsf(q[0] - 3) < 0.001f && fabsf(q[1]) < 0.001f);
    d = box_path_arc_closest(arc, (vec3){14, 0, 3}, q);
    test_assert(fabsf(d - 13) < 0.001f);
    ecs_fini(world);
}

void PathSample_curve_length(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    test_assert(ecs_script_run(world, "path", "using box.geometry\n"
        "p { Path3D: {start: {1, 0, 0}, closed: true, segments: ["
        "{kind: CatmullRom, end: {0, 0, 1}}, {kind: CatmullRom, end: {-1, 0, 0}}, "
        "{kind: CatmullRom, end: {0, 0, -1}}]} }", NULL) == 0);
    const box_path_arc_t *arc = box_path_arc_get(world, ecs_lookup(world, "p"));
    test_assert(arc != NULL && arc->valid);
    test_assert(arc->total > 4 * sqrtf(2) && arc->total < 6.6f);
    vec3 point, tangent;
    box_path_arc_eval(arc, arc->anchors[1], point, tangent);
    test_assert(fabsf(point[0]) < 0.001f && fabsf(point[2] - 1) < 0.001f);
    test_assert(fabsf(tangent[0] + 1) < 0.01f);
    ecs_fini(world);
}

void PathSample_path2d(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    test_assert(ecs_script_run(world, "path", "using box.geometry\n"
        "p { Path2D: {start: {0, 0}, segments: [{kind: Line, end: {3, 4}}]} }", NULL) == 0);
    const box_path_arc_t *arc = box_path_arc_get(world, ecs_lookup(world, "p"));
    test_assert(arc != NULL && arc->valid);
    test_assert(fabsf(arc->total - 5) < 0.001f);
    vec3 point;
    box_path_arc_eval(arc, 5, point, NULL);
    test_assert(fabsf(point[0] - 3) < 0.001f && fabsf(point[1] - 4) < 0.001f);
    test_assert(fabsf(point[2]) < 0.001f);
    ecs_fini(world);
}

void PathSample_invalidated_on_set(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    test_assert(ecs_script_run(world, "path", "using box.geometry\n"
        "p { Path3D: {start: {0, 0, 0}, segments: [{kind: Line, end: {2, 0, 0}}]} }", NULL) == 0);
    ecs_entity_t p = ecs_lookup(world, "p");
    test_assert(fabsf(box_path_arc_get(world, p)->total - 2) < 0.001f);
    test_assert(ecs_script_run(world, "path", "using box.geometry\n"
        "p { Path3D: {start: {0, 0, 0}, segments: [{kind: Line, end: {7, 0, 0}}]} }", NULL) == 0);
    test_assert(fabsf(box_path_arc_get(world, p)->total - 7) < 0.001f);
    ecs_entity_t inst = ecs_new_w_pair(world, EcsIsA, ecs_lookup(world, "p"));
    test_assert(box_path_arc_get(world, inst) == box_path_arc_get(world, p));
    ecs_fini(world);
}

void PathSample_script_functions(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "path", "using box.geometry\nusing box.transform\n"
        "p { Path3D: {start: {0, 0, 0}, segments: [{kind: Line, end: {10, 0, 0}}, "
        "{kind: Line, end: {10, 0, 5}}]} }\n"
        "const pt = path_point(p, 12)\n"
        "const tn = path_tangent(p, 12)\n"
        "point { Position: {pt.x, pt.y, pt.z} }\n"
        "tangent { Position: {tn.x, tn.y, tn.z} }\n"
        "numbers { Position: {path_length(p), path_closest(p, {3, 5, 0}), "
        "path_anchor(p, 1)} }\n"
        "count { Position: {path_points(p), path_points(0), path_length(0)} }", NULL) == 0);
    const Position *pt = ecs_get(world, ecs_lookup(world, "point"), Position);
    test_assert(fabs(pt->x - 10) < 0.001 && fabs(pt->z - 2) < 0.001);
    const Position *tn = ecs_get(world, ecs_lookup(world, "tangent"), Position);
    test_assert(fabs(tn->z - 1) < 0.001);
    const Position *n = ecs_get(world, ecs_lookup(world, "numbers"), Position);
    test_assert(fabs(n->x - 15) < 0.001 && fabs(n->y - 3) < 0.001 && fabs(n->z - 10) < 0.001);
    const Position *c = ecs_get(world, ecs_lookup(world, "count"), Position);
    test_assert(fabs(c->x - 3) < 0.001 && c->y == 0 && c->z == 0);
    ecs_fini(world);
}

void PathSample_fit_freehand_bend(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "stroke", "using box.geometry\nusing box.types\n"
        "fn draw_bend() -> Path3D {\n"
        "mut samples: vec3[] = []\n"
        "for i in 0..81 {\n"
        "  const u: f32 = i / 80.0\n"
        "  const t = u * u\n"
        "  samples.push({12 * t * t, t, 16 * t * (1 - t)})\n"
        "}\n"
        "path_fit(samples, 0.1)\n}\n"
        "bend { Path3D: draw_bend() }\n"
        "straight { Path3D: path_fit([{0,0,0},{2,0,1},{2,0,1},{8,0,4}], 0.1) }",
        NULL), 0);
    const box_path_arc_t *bend = box_path_arc_get(world, ecs_lookup(world, "bend"));
    test_assert(bend != NULL);
    test_int(bend->count, 2);
    for (int i = 0; i <= 80; i ++) {
        float t = (float)i / 80;
        vec3 expected = {12 * t * t, t, 16 * t * (1 - t)}, nearest;
        box_path_arc_closest(bend, expected, nearest);
        test_assert(glm_vec3_distance(expected, nearest) <= 0.1f);
    }
    const box_path_arc_t *straight = box_path_arc_get(world, ecs_lookup(world, "straight"));
    test_assert(straight != NULL);
    test_int(straight->count, 1);
    ecs_fini(world);
}
