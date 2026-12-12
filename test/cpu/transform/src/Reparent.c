#include <box.h>
#include <bake_test.h>
#include <math.h>

void Reparent_change_parent(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 3}, {1, 0}, {1, 3}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t p1 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p1, DynamicTransform);
        }
        ecs_entity_t p2 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p2, DynamicTransform);
        }
        ecs_set(world, p1, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, p2, Position, {0.0f, 20.0f, 0.0f});
        ecs_set(world, p2, Rotation, {0.0f, 0.0f, 1.5707964f});
        ecs_entity_t e = (kinds & 1)
            ? ecs_new_w_parent(world, p1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, p1);
        if (dynamic) {
            ecs_add(world, e, DynamicTransform);
        }
        ecs_set(world, e, Position, {1.0f, 2.0f, 3.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                11.0f, 2.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        if (kinds & 2) {
            ecs_set(world, e, EcsParent, {p2});
        } else {
            ecs_add_pair(world, e, EcsChildOf, p2);
        }

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 21.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_fini(world);
    }
}

void Reparent_change_parent_w_scale(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 3}, {1, 0}, {1, 3}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t p1 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p1, DynamicTransform);
        }
        ecs_entity_t p2 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p2, DynamicTransform);
        }
        ecs_set(world, p1, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, p2, Position, {0.0f, 0.0f, 5.0f});
        ecs_set(world, p2, Scale, {2.0f, 3.0f, 4.0f});
        ecs_entity_t e = (kinds & 1)
            ? ecs_new_w_parent(world, p1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, p1);
        if (dynamic) {
            ecs_add(world, e, DynamicTransform);
        }
        ecs_set(world, e, Position, {1.0f, 2.0f, 3.0f});
        ecs_set(world, e, Rotation, {1.5707964f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 3.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 4.0f, 0.0f,
                0.0f, 0.0f, 5.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, -1.0f, 0.0f, 0.0f,
                11.0f, 2.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        if (kinds & 2) {
            ecs_set(world, e, EcsParent, {p2});
        } else {
            ecs_add_pair(world, e, EcsChildOf, p2);
        }

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 3.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 4.0f, 0.0f,
                0.0f, 0.0f, 5.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 4.0f, 0.0f,
                0.0f, -3.0f, 0.0f, 0.0f,
                2.0f, 6.0f, 17.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_fini(world);
    }
}

void Reparent_change_parent_w_children(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 15}, {1, 0}, {1, 15}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t p1 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p1, DynamicTransform);
        }
        ecs_entity_t p2 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p2, DynamicTransform);
        }
        ecs_set(world, p1, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, p2, Position, {0.0f, 20.0f, 0.0f});
        ecs_set(world, p2, Rotation, {0.0f, 0.0f, 1.5707964f});
        ecs_entity_t e = (kinds & 1)
            ? ecs_new_w_parent(world, p1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, p1);
        if (dynamic) {
            ecs_add(world, e, DynamicTransform);
        }
        ecs_entity_t c = (kinds & 2)
            ? ecs_new_w_parent(world, e, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e);
        if (dynamic) {
            ecs_add(world, c, DynamicTransform);
        }
        ecs_entity_t g = (kinds & 4)
            ? ecs_new_w_parent(world, c, NULL)
            : ecs_new_w_pair(world, EcsChildOf, c);
        if (dynamic) {
            ecs_add(world, g, DynamicTransform);
        }
        ecs_set(world, e, Position, {1.0f, 2.0f, 3.0f});
        ecs_set(world, c, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, g, Position, {0.0f, 1.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                11.0f, 2.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                12.0f, 2.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, g, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                12.0f, 3.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        if (kinds & 8) {
            ecs_set(world, e, EcsParent, {p2});
        } else {
            ecs_add_pair(world, e, EcsChildOf, p2);
        }

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 21.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 22.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, g, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -3.0f, 22.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_fini(world);
    }
}

void Reparent_change_kind(void) {
    const int32_t modes[4][2] = {{0, 4}, {0, 3}, {1, 4}, {1, 3}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t p1 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p1, DynamicTransform);
        }
        ecs_entity_t p2 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p2, DynamicTransform);
        }
        ecs_set(world, p1, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, p2, Position, {0.0f, 20.0f, 0.0f});
        ecs_set(world, p2, Rotation, {0.0f, 0.0f, 1.5707964f});
        ecs_entity_t e = (kinds & 1)
            ? ecs_new_w_parent(world, p1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, p1);
        if (dynamic) {
            ecs_add(world, e, DynamicTransform);
        }
        ecs_set(world, e, Position, {1.0f, 2.0f, 3.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                11.0f, 2.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        if (kinds & 2) {
            ecs_remove(world, e, EcsParent);
        } else {
            ecs_remove_pair(world, e, EcsChildOf, p1);
        }
        if (kinds & 4) {
            ecs_set(world, e, EcsParent, {p2});
        } else {
            ecs_add_pair(world, e, EcsChildOf, p2);
        }

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 21.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_fini(world);
    }
}

void Reparent_change_kind_w_children(void) {
    const int32_t modes[4][2] = {{0, 8}, {0, 7}, {1, 8}, {1, 7}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t p1 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p1, DynamicTransform);
        }
        ecs_entity_t p2 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p2, DynamicTransform);
        }
        ecs_set(world, p1, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, p2, Position, {0.0f, 20.0f, 0.0f});
        ecs_set(world, p2, Rotation, {0.0f, 0.0f, 1.5707964f});
        ecs_entity_t e = (kinds & 1)
            ? ecs_new_w_parent(world, p1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, p1);
        if (dynamic) {
            ecs_add(world, e, DynamicTransform);
        }
        ecs_entity_t c = (kinds & 2)
            ? ecs_new_w_parent(world, e, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e);
        if (dynamic) {
            ecs_add(world, c, DynamicTransform);
        }
        ecs_set(world, e, Position, {1.0f, 2.0f, 3.0f});
        ecs_set(world, c, Position, {1.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                11.0f, 2.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                12.0f, 2.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        if (kinds & 4) {
            ecs_remove(world, e, EcsParent);
        } else {
            ecs_remove_pair(world, e, EcsChildOf, p1);
        }
        if (kinds & 8) {
            ecs_set(world, e, EcsParent, {p2});
        } else {
            ecs_add_pair(world, e, EcsChildOf, p2);
        }

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 21.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 22.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_fini(world);
    }
}

void Reparent_change_kind_same_parent(void) {
    const int32_t modes[4][2] = {{0, 4}, {0, 3}, {1, 4}, {1, 3}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t p1 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p1, DynamicTransform);
        }
        ecs_entity_t p2 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p2, DynamicTransform);
        }
        ecs_set(world, p1, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, p2, Position, {0.0f, 20.0f, 0.0f});
        ecs_set(world, p2, Rotation, {0.0f, 0.0f, 1.5707964f});
        ecs_entity_t e = (kinds & 1)
            ? ecs_new_w_parent(world, p2, NULL)
            : ecs_new_w_pair(world, EcsChildOf, p2);
        if (dynamic) {
            ecs_add(world, e, DynamicTransform);
        }
        ecs_set(world, e, Position, {1.0f, 2.0f, 3.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 21.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        if (kinds & 2) {
            ecs_remove(world, e, EcsParent);
        } else {
            ecs_remove_pair(world, e, EcsChildOf, p2);
        }
        if (kinds & 4) {
            ecs_set(world, e, EcsParent, {p2});
        } else {
            ecs_add_pair(world, e, EcsChildOf, p2);
        }

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 21.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_fini(world);
    }
}

void Reparent_to_root(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 7}, {1, 0}, {1, 7}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t p1 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p1, DynamicTransform);
        }
        ecs_entity_t p2 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p2, DynamicTransform);
        }
        ecs_set(world, p1, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, p2, Position, {0.0f, 20.0f, 0.0f});
        ecs_set(world, p2, Rotation, {0.0f, 0.0f, 1.5707964f});
        ecs_entity_t e = (kinds & 1)
            ? ecs_new_w_parent(world, p2, NULL)
            : ecs_new_w_pair(world, EcsChildOf, p2);
        if (dynamic) {
            ecs_add(world, e, DynamicTransform);
        }
        ecs_entity_t c = (kinds & 2)
            ? ecs_new_w_parent(world, e, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e);
        if (dynamic) {
            ecs_add(world, c, DynamicTransform);
        }
        ecs_set(world, e, Position, {1.0f, 2.0f, 3.0f});
        ecs_set(world, c, Position, {1.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 21.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 22.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        if (kinds & 4) {
            ecs_remove(world, e, EcsParent);
        } else {
            ecs_remove_pair(world, e, EcsChildOf, p2);
        }

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 2.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                2.0f, 2.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_fini(world);
    }
}

void Reparent_from_root(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 3}, {1, 0}, {1, 3}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t p1 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p1, DynamicTransform);
        }
        ecs_entity_t p2 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p2, DynamicTransform);
        }
        ecs_set(world, p1, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, p2, Position, {0.0f, 20.0f, 0.0f});
        ecs_set(world, p2, Rotation, {0.0f, 0.0f, 1.5707964f});
        ecs_entity_t e = ecs_new(world);
        if (dynamic) {
            ecs_add(world, e, DynamicTransform);
        }
        ecs_entity_t c = (kinds & 1)
            ? ecs_new_w_parent(world, e, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e);
        if (dynamic) {
            ecs_add(world, c, DynamicTransform);
        }
        ecs_set(world, e, Position, {1.0f, 2.0f, 3.0f});
        ecs_set(world, c, Position, {1.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 2.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                2.0f, 2.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        if (kinds & 2) {
            ecs_set(world, e, EcsParent, {p2});
        } else {
            ecs_add_pair(world, e, EcsChildOf, p2);
        }

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 21.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 22.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_fini(world);
    }
}

void Reparent_change_parent_deeper(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 31}, {1, 0}, {1, 31}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t a = ecs_new(world);
        if (dynamic) {
            ecs_add(world, a, DynamicTransform);
        }
        ecs_entity_t b = (kinds & 1)
            ? ecs_new_w_parent(world, a, NULL)
            : ecs_new_w_pair(world, EcsChildOf, a);
        if (dynamic) {
            ecs_add(world, b, DynamicTransform);
        }
        ecs_entity_t d = (kinds & 2)
            ? ecs_new_w_parent(world, b, NULL)
            : ecs_new_w_pair(world, EcsChildOf, b);
        if (dynamic) {
            ecs_add(world, d, DynamicTransform);
        }
        ecs_entity_t r = ecs_new(world);
        if (dynamic) {
            ecs_add(world, r, DynamicTransform);
        }
        ecs_entity_t e = (kinds & 4)
            ? ecs_new_w_parent(world, r, NULL)
            : ecs_new_w_pair(world, EcsChildOf, r);
        if (dynamic) {
            ecs_add(world, e, DynamicTransform);
        }
        ecs_entity_t c = (kinds & 8)
            ? ecs_new_w_parent(world, e, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e);
        if (dynamic) {
            ecs_add(world, c, DynamicTransform);
        }
        ecs_set(world, a, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, b, Position, {0.0f, 1.0f, 0.0f});
        ecs_set(world, b, Rotation, {0.0f, 0.0f, 1.5707964f});
        ecs_set(world, d, Position, {0.0f, 0.0f, 1.0f});
        ecs_set(world, r, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, e, Position, {1.0f, 1.0f, 1.0f});
        ecs_set(world, c, Position, {2.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, a, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, b, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 1.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, d, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 1.0f, 1.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, r, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                11.0f, 1.0f, 1.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                13.0f, 1.0f, 1.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        if (kinds & 16) {
            ecs_set(world, e, EcsParent, {d});
        } else {
            ecs_add_pair(world, e, EcsChildOf, d);
        }

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, a, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, b, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 1.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, d, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 1.0f, 1.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, r, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 2.0f, 2.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 4.0f, 2.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_fini(world);
    }
}

void Reparent_change_parent_shallower(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 31}, {1, 0}, {1, 31}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t a = ecs_new(world);
        if (dynamic) {
            ecs_add(world, a, DynamicTransform);
        }
        ecs_entity_t b = (kinds & 1)
            ? ecs_new_w_parent(world, a, NULL)
            : ecs_new_w_pair(world, EcsChildOf, a);
        if (dynamic) {
            ecs_add(world, b, DynamicTransform);
        }
        ecs_entity_t d = (kinds & 2)
            ? ecs_new_w_parent(world, b, NULL)
            : ecs_new_w_pair(world, EcsChildOf, b);
        if (dynamic) {
            ecs_add(world, d, DynamicTransform);
        }
        ecs_entity_t r = ecs_new(world);
        if (dynamic) {
            ecs_add(world, r, DynamicTransform);
        }
        ecs_entity_t e = (kinds & 4)
            ? ecs_new_w_parent(world, d, NULL)
            : ecs_new_w_pair(world, EcsChildOf, d);
        if (dynamic) {
            ecs_add(world, e, DynamicTransform);
        }
        ecs_entity_t c = (kinds & 8)
            ? ecs_new_w_parent(world, e, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e);
        if (dynamic) {
            ecs_add(world, c, DynamicTransform);
        }
        ecs_set(world, a, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, b, Position, {0.0f, 1.0f, 0.0f});
        ecs_set(world, b, Rotation, {0.0f, 0.0f, 1.5707964f});
        ecs_set(world, d, Position, {0.0f, 0.0f, 1.0f});
        ecs_set(world, r, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, e, Position, {1.0f, 1.0f, 1.0f});
        ecs_set(world, c, Position, {2.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, a, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, b, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 1.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, d, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 1.0f, 1.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, r, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 2.0f, 2.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 4.0f, 2.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        if (kinds & 16) {
            ecs_set(world, e, EcsParent, {r});
        } else {
            ecs_add_pair(world, e, EcsChildOf, r);
        }

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, a, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, b, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 1.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, d, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 1.0f, 1.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, r, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                11.0f, 1.0f, 1.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                13.0f, 1.0f, 1.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_fini(world);
    }
}

void Reparent_change_parent_deeper_and_back(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 127}, {1, 0}, {1, 127}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t a = ecs_new(world);
        if (dynamic) {
            ecs_add(world, a, DynamicTransform);
        }
        ecs_entity_t b = (kinds & 1)
            ? ecs_new_w_parent(world, a, NULL)
            : ecs_new_w_pair(world, EcsChildOf, a);
        if (dynamic) {
            ecs_add(world, b, DynamicTransform);
        }
        ecs_entity_t d = (kinds & 2)
            ? ecs_new_w_parent(world, b, NULL)
            : ecs_new_w_pair(world, EcsChildOf, b);
        if (dynamic) {
            ecs_add(world, d, DynamicTransform);
        }
        ecs_entity_t e = (kinds & 4)
            ? ecs_new_w_parent(world, a, NULL)
            : ecs_new_w_pair(world, EcsChildOf, a);
        if (dynamic) {
            ecs_add(world, e, DynamicTransform);
        }
        ecs_entity_t c = (kinds & 8)
            ? ecs_new_w_parent(world, e, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e);
        if (dynamic) {
            ecs_add(world, c, DynamicTransform);
        }
        ecs_entity_t g = (kinds & 16)
            ? ecs_new_w_parent(world, c, NULL)
            : ecs_new_w_pair(world, EcsChildOf, c);
        if (dynamic) {
            ecs_add(world, g, DynamicTransform);
        }
        ecs_set(world, a, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, b, Position, {0.0f, 1.0f, 0.0f});
        ecs_set(world, d, Position, {0.0f, 0.0f, 1.0f});
        ecs_set(world, d, Rotation, {0.0f, 0.0f, 1.5707964f});
        ecs_set(world, e, Position, {1.0f, 1.0f, 1.0f});
        ecs_set(world, c, Position, {2.0f, 0.0f, 0.0f});
        ecs_set(world, g, Position, {0.0f, 3.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, a, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, b, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 1.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, d, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 1.0f, 1.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                2.0f, 1.0f, 1.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                4.0f, 1.0f, 1.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, g, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                4.0f, 4.0f, 1.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        if (kinds & 32) {
            ecs_set(world, e, EcsParent, {d});
        } else {
            ecs_add_pair(world, e, EcsChildOf, d);
        }

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, a, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, b, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 1.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, d, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 1.0f, 1.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 2.0f, 2.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 4.0f, 2.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, g, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -3.0f, 4.0f, 2.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        if (kinds & 64) {
            ecs_set(world, e, EcsParent, {a});
        } else {
            ecs_add_pair(world, e, EcsChildOf, a);
        }

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, a, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, b, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 1.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, d, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 1.0f, 1.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                2.0f, 1.0f, 1.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                4.0f, 1.0f, 1.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, g, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                4.0f, 4.0f, 1.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_fini(world);
    }
}

void Reparent_to_non_transformable(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 15}, {1, 0}, {1, 15}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t a = ecs_new(world);
        if (dynamic) {
            ecs_add(world, a, DynamicTransform);
        }
        ecs_entity_t n = (kinds & 1)
            ? ecs_new_w_parent(world, a, NULL)
            : ecs_new_w_pair(world, EcsChildOf, a);
        if (dynamic) {
            ecs_add(world, n, DynamicTransform);
        }
        ecs_entity_t p1 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p1, DynamicTransform);
        }
        ecs_entity_t e = (kinds & 2)
            ? ecs_new_w_parent(world, p1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, p1);
        if (dynamic) {
            ecs_add(world, e, DynamicTransform);
        }
        ecs_entity_t c = (kinds & 4)
            ? ecs_new_w_parent(world, e, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e);
        if (dynamic) {
            ecs_add(world, c, DynamicTransform);
        }
        ecs_set(world, a, Position, {0.0f, 10.0f, 0.0f});
        ecs_set(world, a, Rotation, {0.0f, 0.0f, 1.5707964f});
        ecs_set(world, p1, Position, {5.0f, 0.0f, 0.0f});
        ecs_set(world, e, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, c, Position, {0.0f, 1.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, a, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 10.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        test_assert(!ecs_has(world, n, WorldTransform));
        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                5.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                6.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                6.0f, 1.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        if (kinds & 8) {
            ecs_set(world, e, EcsParent, {n});
        } else {
            ecs_add_pair(world, e, EcsChildOf, n);
        }

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, a, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 10.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        test_assert(!ecs_has(world, n, WorldTransform));
        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                5.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 11.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -1.0f, 11.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_fini(world);
    }
}

void Reparent_from_non_transformable(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 15}, {1, 0}, {1, 15}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t a = ecs_new(world);
        if (dynamic) {
            ecs_add(world, a, DynamicTransform);
        }
        ecs_entity_t n = (kinds & 1)
            ? ecs_new_w_parent(world, a, NULL)
            : ecs_new_w_pair(world, EcsChildOf, a);
        if (dynamic) {
            ecs_add(world, n, DynamicTransform);
        }
        ecs_entity_t p1 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p1, DynamicTransform);
        }
        ecs_entity_t e = (kinds & 2)
            ? ecs_new_w_parent(world, n, NULL)
            : ecs_new_w_pair(world, EcsChildOf, n);
        if (dynamic) {
            ecs_add(world, e, DynamicTransform);
        }
        ecs_entity_t c = (kinds & 4)
            ? ecs_new_w_parent(world, e, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e);
        if (dynamic) {
            ecs_add(world, c, DynamicTransform);
        }
        ecs_set(world, a, Position, {0.0f, 10.0f, 0.0f});
        ecs_set(world, a, Rotation, {0.0f, 0.0f, 1.5707964f});
        ecs_set(world, p1, Position, {5.0f, 0.0f, 0.0f});
        ecs_set(world, e, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, c, Position, {0.0f, 1.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, a, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 10.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        test_assert(!ecs_has(world, n, WorldTransform));
        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                5.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 11.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -1.0f, 11.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        if (kinds & 8) {
            ecs_set(world, e, EcsParent, {p1});
        } else {
            ecs_add_pair(world, e, EcsChildOf, p1);
        }

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, a, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 10.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        test_assert(!ecs_has(world, n, WorldTransform));
        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                5.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                6.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                6.0f, 1.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_fini(world);
    }
}

void Reparent_change_parent_of_non_transformable(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 7}, {1, 0}, {1, 7}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t p1 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p1, DynamicTransform);
        }
        ecs_entity_t p2 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p2, DynamicTransform);
        }
        ecs_set(world, p1, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, p2, Position, {0.0f, 20.0f, 0.0f});
        ecs_set(world, p2, Rotation, {0.0f, 0.0f, 1.5707964f});
        ecs_entity_t n = (kinds & 1)
            ? ecs_new_w_parent(world, p1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, p1);
        if (dynamic) {
            ecs_add(world, n, DynamicTransform);
        }
        ecs_entity_t e = (kinds & 2)
            ? ecs_new_w_parent(world, n, NULL)
            : ecs_new_w_pair(world, EcsChildOf, n);
        if (dynamic) {
            ecs_add(world, e, DynamicTransform);
        }
        ecs_set(world, e, Position, {1.0f, 2.0f, 3.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        test_assert(!ecs_has(world, n, WorldTransform));
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                11.0f, 2.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        if (kinds & 4) {
            ecs_set(world, n, EcsParent, {p2});
        } else {
            ecs_add_pair(world, n, EcsChildOf, p2);
        }

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        test_assert(!ecs_has(world, n, WorldTransform));
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 21.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_fini(world);
    }
}

void Reparent_non_transformable_to_root(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 7}, {1, 0}, {1, 7}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t p1 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p1, DynamicTransform);
        }
        ecs_entity_t p2 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p2, DynamicTransform);
        }
        ecs_set(world, p1, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, p2, Position, {0.0f, 20.0f, 0.0f});
        ecs_set(world, p2, Rotation, {0.0f, 0.0f, 1.5707964f});
        ecs_entity_t n = (kinds & 1)
            ? ecs_new_w_parent(world, p2, NULL)
            : ecs_new_w_pair(world, EcsChildOf, p2);
        if (dynamic) {
            ecs_add(world, n, DynamicTransform);
        }
        ecs_entity_t e = (kinds & 2)
            ? ecs_new_w_parent(world, n, NULL)
            : ecs_new_w_pair(world, EcsChildOf, n);
        if (dynamic) {
            ecs_add(world, e, DynamicTransform);
        }
        ecs_set(world, e, Position, {1.0f, 2.0f, 3.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        test_assert(!ecs_has(world, n, WorldTransform));
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 21.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        if (kinds & 4) {
            ecs_remove(world, n, EcsParent);
        } else {
            ecs_remove_pair(world, n, EcsChildOf, p2);
        }

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        test_assert(!ecs_has(world, n, WorldTransform));
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 2.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_fini(world);
    }
}

void Reparent_move_old_parent(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 3}, {1, 0}, {1, 3}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t p1 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p1, DynamicTransform);
        }
        ecs_entity_t p2 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, p2, DynamicTransform);
        }
        ecs_set(world, p1, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, p2, Position, {0.0f, 20.0f, 0.0f});
        ecs_set(world, p2, Rotation, {0.0f, 0.0f, 1.5707964f});
        ecs_entity_t e = (kinds & 1)
            ? ecs_new_w_parent(world, p1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, p1);
        if (dynamic) {
            ecs_add(world, e, DynamicTransform);
        }
        ecs_set(world, e, Position, {1.0f, 2.0f, 3.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                11.0f, 2.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        if (kinds & 2) {
            ecs_set(world, e, EcsParent, {p2});
        } else {
            ecs_add_pair(world, e, EcsChildOf, p2);
        }

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 21.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_set(world, p1, Position, {100.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                100.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 21.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_set(world, p2, Position, {0.0f, 30.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                100.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 30.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 31.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_fini(world);
    }
}

void Reparent_change_parent_and_set_position(void) {
    const int32_t modes[2] = {0, 7};

    for (int32_t v = 0; v < 2; v ++) {
        int32_t kinds = modes[v];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t p1 = ecs_new(world);
        ecs_entity_t p2 = ecs_new(world);
        ecs_set(world, p1, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, p2, Position, {0.0f, 20.0f, 0.0f});
        ecs_set(world, p2, Rotation, {0.0f, 0.0f, 1.5707964f});
        ecs_entity_t e = (kinds & 1)
            ? ecs_new_w_parent(world, p1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, p1);
        ecs_entity_t c = (kinds & 2)
            ? ecs_new_w_parent(world, e, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e);
        ecs_set(world, e, Position, {1.0f, 2.0f, 3.0f});
        ecs_set(world, c, Position, {1.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                11.0f, 2.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                12.0f, 2.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        if (kinds & 4) {
            ecs_set(world, e, EcsParent, {p2});
        } else {
            ecs_add_pair(world, e, EcsChildOf, p2);
        }
        ecs_set(world, e, Position, {1.0f, 2.0f, 3.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 21.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 22.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_set(world, p1, Position, {100.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                100.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, p2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 21.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }
        {
            const WorldTransform *t = ecs_get(world, c, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -2.0f, 22.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_fini(world);
    }
}
