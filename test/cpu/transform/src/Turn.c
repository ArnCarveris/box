#include <box.h>
#include <bake_test.h>
#include <math.h>

static const float turn_angles[][3] = {
    {0.0f, 0.0f, 0.0f},
    {0.3f, 0.5f, 0.2f},
    {-1.2f, 2.9f, -0.7f},
    {1.4f, -3.0f, 3.1f},
    {0.0f, 1.5707f, 0.0f},
    {-0.4f, -2.2f, 1.9f}
};

void Turn_rotation_from_matrix(void) {
    int32_t i, c, k;
    for (i = 0; i < (int32_t)(sizeof(turn_angles) / sizeof(turn_angles[0])); i ++) {
        const float *a = turn_angles[i];
        WorldTransform t, back;
        Rotation r;
        box_transform_local(&(Position){0}, &(Rotation){a[0], a[1], a[2]}, NULL, &t);
        box_transform_rotation(t.basis, &r);
        test_assert(r.x >= -GLM_PI_2f - 1e-5f && r.x <= GLM_PI_2f + 1e-5f);
        box_transform_local(&(Position){0}, &r, NULL, &back);
        for (c = 0; c < 3; c ++) {
            for (k = 0; k < 3; k ++) {
                test_assert(fabsf(back.basis[c][k] - t.basis[c][k]) < 1e-4f);
            }
        }
    }
}

void Turn_rotation_from_matrix_pole(void) {
    const float a[][3] = {{GLM_PI_2f, 0.6f, 0.3f}, {-GLM_PI_2f, -1.1f, 0.8f}};
    int32_t i, c, k;
    for (i = 0; i < 2; i ++) {
        WorldTransform t, back;
        Rotation r;
        box_transform_local(&(Position){0}, &(Rotation){a[i][0], a[i][1], a[i][2]}, NULL, &t);
        box_transform_rotation(t.basis, &r);
        test_assert(fabsf(r.z) < 1e-6f);
        box_transform_local(&(Position){0}, &r, NULL, &back);
        for (c = 0; c < 3; c ++) {
            for (k = 0; k < 3; k ++) {
                test_assert(fabsf(back.basis[c][k] - t.basis[c][k]) < 1e-3f);
            }
        }
    }
}

void Turn_turn_about_parent_axis(void) {
    vec3 axes[] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.3f, -0.8f, 0.5f}};
    int32_t i, j, c, k;
    for (i = 0; i < (int32_t)(sizeof(turn_angles) / sizeof(turn_angles[0])); i ++) {
        for (j = 0; j < 4; j ++) {
            const float *a = turn_angles[i];
            Rotation r = {a[0], a[1], a[2]}, out;
            WorldTransform before, after;
            mat4 turn;
            mat3 turn3, expect;
            vec3 axis;
            glm_vec3_normalize_to(axes[j], axis);
            box_transform_turn(&r, axes[j], 0.7f, &out);
            box_transform_local(&(Position){0}, &r, NULL, &before);
            box_transform_local(&(Position){0}, &out, NULL, &after);
            glm_rotate_make(turn, 0.7f, axis);
            glm_mat4_pick3(turn, turn3);
            glm_mat3_mul(turn3, before.basis, expect);
            for (c = 0; c < 3; c ++) {
                for (k = 0; k < 3; k ++) {
                    test_assert(fabsf(after.basis[c][k] - expect[c][k]) < 1e-4f);
                }
            }
        }
    }
}

void Turn_turn_about_own_axis(void) {
    Rotation r = {0.4f, -0.9f, 0.3f}, out;
    WorldTransform before, after;
    mat4 turn;
    mat3 turn3, expect;
    int32_t c, k;
    box_transform_local(&(Position){0}, &r, NULL, &before);
    box_transform_turn(&r, before.basis[2], -1.1f, &out);
    box_transform_local(&(Position){0}, &out, NULL, &after);
    glm_rotate_make(turn, -1.1f, (vec3){0, 0, 1});
    glm_mat4_pick3(turn, turn3);
    glm_mat3_mul(before.basis, turn3, expect);
    for (c = 0; c < 3; c ++) {
        for (k = 0; k < 3; k ++) {
            test_assert(fabsf(after.basis[c][k] - expect[c][k]) < 1e-4f);
        }
    }

    test_assert(fabsf(after.basis[2][0] - before.basis[2][0]) < 1e-4f);
    test_assert(fabsf(after.basis[2][1] - before.basis[2][1]) < 1e-4f);
    test_assert(fabsf(after.basis[2][2] - before.basis[2][2]) < 1e-4f);
}

void Turn_turn_zero_axis(void) {
    Rotation r = {0.2f, 0.4f, -0.6f}, out;
    box_transform_turn(&r, (vec3){0, 0, 0}, 1.0f, &out);
    test_flt(out.x, r.x);
    test_flt(out.y, r.y);
    test_flt(out.z, r.z);
}

void Turn_turn_from_script(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxTransform);

    test_assert(ecs_script_run(world, "turn",
        "e { box.transform.Rotation: box.transform.rotate({0, 0.5, 0}, {0, 1, 0}, 0.25) }\n"
        "f { box.transform.Rotation: box.transform.rotate({0, 0, 0}, {0, 0, 2}, -0.5) }\n",
        NULL) == 0);

    const Rotation *e = ecs_get(world, ecs_lookup(world, "e"), Rotation);
    test_assert(e != NULL);
    test_assert(fabsf(e->x) < 1e-5f);
    test_assert(fabsf(e->y - 0.75f) < 1e-5f);
    test_assert(fabsf(e->z) < 1e-5f);

    const Rotation *f = ecs_get(world, ecs_lookup(world, "f"), Rotation);
    test_assert(f != NULL);
    test_assert(fabsf(f->x) < 1e-5f);
    test_assert(fabsf(f->y) < 1e-5f);
    test_assert(fabsf(f->z + 0.5f) < 1e-5f);

    ecs_fini(world);
}

void Turn_basis_rotation_from_script(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxTransform);

    WorldTransform t;
    char code[512];
    box_transform_local(&(Position){1, 2, 3}, &(Rotation){0.3f, 0.5f, 0.2f},
        &(Scale){2, 3, 0.5f}, &t);
    snprintf(code, sizeof(code),
        "e { box.transform.Rotation: box.transform.basis_rotation("
        "{v: [%f, %f, %f, %f, %f, %f, %f, %f, %f]}) }\n",
        (double)t.basis[0][0], (double)t.basis[0][1], (double)t.basis[0][2],
        (double)t.basis[1][0], (double)t.basis[1][1], (double)t.basis[1][2],
        (double)t.basis[2][0], (double)t.basis[2][1], (double)t.basis[2][2]);
    test_assert(ecs_script_run(world, "basis", code, NULL) == 0);

    const Rotation *r = ecs_get(world, ecs_lookup(world, "e"), Rotation);
    test_assert(r != NULL);
    test_assert(fabsf(r->x - 0.3f) < 1e-4f);
    test_assert(fabsf(r->y - 0.5f) < 1e-4f);
    test_assert(fabsf(r->z - 0.2f) < 1e-4f);

    ecs_fini(world);
}

void Turn_turn_local_about_own_axis(void) {
    int32_t i, k, c;
    for (i = 0; i < 6; i ++) {
        Rotation r = {turn_angles[i][0], turn_angles[i][1], turn_angles[i][2]}, local, parent;
        WorldTransform t;
        box_transform_local(&(Position){0, 0, 0}, &r, NULL, &t);
        for (k = 0; k < 3; k ++) {
            vec3 own = {k == 0, k == 1, k == 2};
            WorldTransform a, b;
            box_transform_turn_local(&r, own, 0.7f, &local);
            box_transform_turn(&r, t.basis[k], 0.7f, &parent);
            box_transform_local(&(Position){0, 0, 0}, &local, NULL, &a);
            box_transform_local(&(Position){0, 0, 0}, &parent, NULL, &b);
            for (c = 0; c < 9; c ++) {
                test_assert(fabsf(a.basis[c / 3][c % 3] - b.basis[c / 3][c % 3]) < 1e-4f);
            }
        }
    }
}

void Turn_turn_local_from_script(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxTransform);

    test_assert(ecs_script_run(world, "turn",
        "e { box.transform.Rotation: box.transform.rotate_local({0, 0.5, 0}, {0, 0, 1}, 0.25) }\n"
        "f { box.transform.Rotation: box.transform.rotate_local({0, 0.5, 0}, {0, 0, 0}, 1) }\n",
        NULL) == 0);

    const Rotation *e = ecs_get(world, ecs_lookup(world, "e"), Rotation);
    test_assert(e != NULL);
    test_assert(fabsf(e->x) < 1e-5f);
    test_assert(fabsf(e->y - 0.5f) < 1e-5f);
    test_assert(fabsf(e->z - 0.25f) < 1e-5f);

    const Rotation *f = ecs_get(world, ecs_lookup(world, "f"), Rotation);
    test_assert(f != NULL);
    test_assert(fabsf(f->y - 0.5f) < 1e-5f);

    ecs_fini(world);
}
