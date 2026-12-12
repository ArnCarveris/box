#include <box.h>
#include <bake_test.h>
#include <math.h>

void Remove_remove_rotation_root(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 3}, {1, 0}, {1, 3}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t e0 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, e0, DynamicTransform);
        }
        ecs_entity_t e1 = (kinds & 1)
            ? ecs_new_w_parent(world, e0, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e0);
        if (dynamic) {
            ecs_add(world, e1, DynamicTransform);
        }
        ecs_entity_t e2 = (kinds & 2)
            ? ecs_new_w_parent(world, e1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e1);
        if (dynamic) {
            ecs_add(world, e2, DynamicTransform);
        }

        ecs_set(world, e0, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, e1, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, e2, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, e0, Rotation, {0.0f, 0.0f, 1.5707963f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, e0, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, e1, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, e2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 2.0f, 0.0f, 1.0f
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

        ecs_remove(world, e0, Rotation);

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, e0, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, e1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                2.0f, 0.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, e2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                3.0f, 0.0f, 0.0f, 1.0f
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

void Remove_remove_rotation_mid(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 3}, {1, 0}, {1, 3}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t e0 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, e0, DynamicTransform);
        }
        ecs_entity_t e1 = (kinds & 1)
            ? ecs_new_w_parent(world, e0, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e0);
        if (dynamic) {
            ecs_add(world, e1, DynamicTransform);
        }
        ecs_entity_t e2 = (kinds & 2)
            ? ecs_new_w_parent(world, e1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e1);
        if (dynamic) {
            ecs_add(world, e2, DynamicTransform);
        }

        ecs_set(world, e0, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, e1, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, e2, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, e1, Rotation, {0.0f, 0.0f, 1.5707963f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, e0, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, e1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                2.0f, 0.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, e2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                2.0f, 1.0f, 0.0f, 1.0f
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

        ecs_remove(world, e1, Rotation);

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, e0, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, e1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                2.0f, 0.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, e2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                3.0f, 0.0f, 0.0f, 1.0f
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

void Remove_remove_rotation_leaf(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 3}, {1, 0}, {1, 3}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t e0 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, e0, DynamicTransform);
        }
        ecs_entity_t e1 = (kinds & 1)
            ? ecs_new_w_parent(world, e0, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e0);
        if (dynamic) {
            ecs_add(world, e1, DynamicTransform);
        }
        ecs_entity_t e2 = (kinds & 2)
            ? ecs_new_w_parent(world, e1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e1);
        if (dynamic) {
            ecs_add(world, e2, DynamicTransform);
        }

        ecs_set(world, e0, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, e1, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, e2, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, e2, Rotation, {0.0f, 0.0f, 1.5707963f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, e0, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, e1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                2.0f, 0.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, e2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                3.0f, 0.0f, 0.0f, 1.0f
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

        ecs_remove(world, e2, Rotation);

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, e0, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, e1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                2.0f, 0.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, e2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                3.0f, 0.0f, 0.0f, 1.0f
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

void Remove_remove_scale_root(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 3}, {1, 0}, {1, 3}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t e0 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, e0, DynamicTransform);
        }
        ecs_entity_t e1 = (kinds & 1)
            ? ecs_new_w_parent(world, e0, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e0);
        if (dynamic) {
            ecs_add(world, e1, DynamicTransform);
        }
        ecs_entity_t e2 = (kinds & 2)
            ? ecs_new_w_parent(world, e1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e1);
        if (dynamic) {
            ecs_add(world, e2, DynamicTransform);
        }

        ecs_set(world, e0, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, e1, Position, {1.0f, 1.0f, 1.0f});
        ecs_set(world, e2, Position, {1.0f, 1.0f, 1.0f});
        ecs_set(world, e0, Scale, {2.0f, 3.0f, 4.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, e0, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 3.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 4.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, e1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 3.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 4.0f, 0.0f,
                3.0f, 3.0f, 4.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, e2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 3.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 4.0f, 0.0f,
                5.0f, 6.0f, 8.0f, 1.0f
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

        ecs_remove(world, e0, Scale);

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, e0, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, e1, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, e2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                3.0f, 2.0f, 2.0f, 1.0f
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

void Remove_remove_scale_mid(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 3}, {1, 0}, {1, 3}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t e0 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, e0, DynamicTransform);
        }
        ecs_entity_t e1 = (kinds & 1)
            ? ecs_new_w_parent(world, e0, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e0);
        if (dynamic) {
            ecs_add(world, e1, DynamicTransform);
        }
        ecs_entity_t e2 = (kinds & 2)
            ? ecs_new_w_parent(world, e1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e1);
        if (dynamic) {
            ecs_add(world, e2, DynamicTransform);
        }

        ecs_set(world, e0, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, e1, Position, {1.0f, 1.0f, 1.0f});
        ecs_set(world, e2, Position, {1.0f, 1.0f, 1.0f});
        ecs_set(world, e1, Scale, {2.0f, 3.0f, 4.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, e0, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, e1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 3.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 4.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, e2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 3.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 4.0f, 0.0f,
                4.0f, 4.0f, 5.0f, 1.0f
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

        ecs_remove(world, e1, Scale);

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, e0, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, e1, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, e2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                3.0f, 2.0f, 2.0f, 1.0f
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

void Remove_remove_scale_leaf(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 3}, {1, 0}, {1, 3}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t e0 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, e0, DynamicTransform);
        }
        ecs_entity_t e1 = (kinds & 1)
            ? ecs_new_w_parent(world, e0, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e0);
        if (dynamic) {
            ecs_add(world, e1, DynamicTransform);
        }
        ecs_entity_t e2 = (kinds & 2)
            ? ecs_new_w_parent(world, e1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e1);
        if (dynamic) {
            ecs_add(world, e2, DynamicTransform);
        }

        ecs_set(world, e0, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, e1, Position, {1.0f, 1.0f, 1.0f});
        ecs_set(world, e2, Position, {1.0f, 1.0f, 1.0f});
        ecs_set(world, e2, Scale, {2.0f, 3.0f, 4.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, e0, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, e1, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, e2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 3.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 4.0f, 0.0f,
                3.0f, 2.0f, 2.0f, 1.0f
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

        ecs_remove(world, e2, Scale);

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, e0, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, e1, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, e2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                3.0f, 2.0f, 2.0f, 1.0f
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

void Remove_remove_position_mid(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 3}, {1, 0}, {1, 3}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t e0 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, e0, DynamicTransform);
        }
        ecs_entity_t e1 = (kinds & 1)
            ? ecs_new_w_parent(world, e0, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e0);
        if (dynamic) {
            ecs_add(world, e1, DynamicTransform);
        }
        ecs_entity_t e2 = (kinds & 2)
            ? ecs_new_w_parent(world, e1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e1);
        if (dynamic) {
            ecs_add(world, e2, DynamicTransform);
        }

        ecs_set(world, e0, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, e0, Rotation, {0.0f, 0.0f, 1.5707963f});
        ecs_set(world, e1, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, e2, Position, {1.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, e0, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, e1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 10.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, e2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 11.0f, 0.0f, 1.0f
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

        ecs_remove(world, e1, Position);

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, e0, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, e2, WorldTransform);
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

        ecs_fini(world);
    }
}

void Remove_remove_position_mid_move_root(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 3}, {1, 0}, {1, 3}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t e0 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, e0, DynamicTransform);
        }
        ecs_entity_t e1 = (kinds & 1)
            ? ecs_new_w_parent(world, e0, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e0);
        if (dynamic) {
            ecs_add(world, e1, DynamicTransform);
        }
        ecs_entity_t e2 = (kinds & 2)
            ? ecs_new_w_parent(world, e1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e1);
        if (dynamic) {
            ecs_add(world, e2, DynamicTransform);
        }

        ecs_set(world, e0, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, e0, Rotation, {0.0f, 0.0f, 1.5707963f});
        ecs_set(world, e1, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, e2, Position, {1.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, e0, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, e1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 10.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, e2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 11.0f, 0.0f, 1.0f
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

        ecs_remove(world, e1, Position);

        ecs_set(world, e0, Position, {2.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, e0, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                2.0f, 0.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, e2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                2.0f, 1.0f, 0.0f, 1.0f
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

void Remove_remove_position_root(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 3}, {1, 0}, {1, 3}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t e0 = ecs_new(world);
        if (dynamic) {
            ecs_add(world, e0, DynamicTransform);
        }
        ecs_entity_t e1 = (kinds & 1)
            ? ecs_new_w_parent(world, e0, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e0);
        if (dynamic) {
            ecs_add(world, e1, DynamicTransform);
        }
        ecs_entity_t e2 = (kinds & 2)
            ? ecs_new_w_parent(world, e1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, e1);
        if (dynamic) {
            ecs_add(world, e2, DynamicTransform);
        }

        ecs_set(world, e0, Position, {5.0f, 0.0f, 0.0f});
        ecs_set(world, e1, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, e2, Position, {1.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, e0, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, e1, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, e2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                7.0f, 0.0f, 0.0f, 1.0f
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

        ecs_remove(world, e0, Position);

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, e1, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, e2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                2.0f, 0.0f, 0.0f, 1.0f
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

void Remove_static_clear_parent(void) {
    const int32_t modes[2] = {0, 3};

    for (int32_t v = 0; v < 2; v ++) {
        int32_t kinds = modes[v];

        // core_fixes/delete_observers
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t parent = ecs_new(world);
        ecs_set(world, parent, Position, {10.0f, 0.0f, 0.0f});
        ecs_entity_t child = (kinds & 1)
            ? ecs_new_w_parent(world, parent, NULL)
            : ecs_new_w_pair(world, EcsChildOf, parent);
        ecs_set(world, child, Position, {1.0f, 0.0f, 0.0f});
        ecs_entity_t grandchild = (kinds & 2)
            ? ecs_new_w_parent(world, child, NULL)
            : ecs_new_w_pair(world, EcsChildOf, child);
        ecs_set(world, grandchild, Position, {1.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        test_flt(ecs_get(world, child, WorldTransform)->position[0], 11.0f);
        test_flt(ecs_get(world, grandchild, WorldTransform)->position[0], 12.0f);

        ecs_clear(world, parent);
        ecs_progress(world, 0);

        test_assert(ecs_is_alive(world, child));
        test_flt(ecs_get(world, child, WorldTransform)->position[0], 1.0f);
        test_flt(ecs_get(world, grandchild, WorldTransform)->position[0], 2.0f);

        ecs_fini(world);
    }
}

void Remove_dynamic_clear_parent(void) {
    const int32_t modes[2] = {0, 3};

    for (int32_t v = 0; v < 2; v ++) {
        int32_t kinds = modes[v];

        // core_fixes/delete_observers
        WorldTransform buf;
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t parent = ecs_new(world);
        ecs_add(world, parent, DynamicTransform);
        ecs_set(world, parent, Position, {10.0f, 0.0f, 0.0f});
        ecs_entity_t child = (kinds & 1)
            ? ecs_new_w_parent(world, parent, NULL)
            : ecs_new_w_pair(world, EcsChildOf, parent);
        ecs_set(world, child, Position, {1.0f, 0.0f, 0.0f});
        ecs_entity_t grandchild = (kinds & 2)
            ? ecs_new_w_parent(world, child, NULL)
            : ecs_new_w_pair(world, EcsChildOf, child);
        ecs_set(world, grandchild, Position, {1.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        test_flt(box_transform_world(world, child, &buf)->position[0], 11.0f);
        test_flt(box_transform_world(world, grandchild, &buf)->position[0], 12.0f);

        ecs_clear(world, parent);
        ecs_progress(world, 0);

        test_assert(ecs_is_alive(world, child));
        test_bool(ecs_has(world, child, DynamicTransform), false);
        test_bool(ecs_has(world, grandchild, DynamicTransform), false);
        test_flt(box_transform_world(world, child, &buf)->position[0], 1.0f);
        test_flt(box_transform_world(world, grandchild, &buf)->position[0], 2.0f);

        ecs_fini(world);
    }
}
