#include <box.h>
#include <bake_test.h>
#include <math.h>

void Siblings_same_table(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 15}, {1, 0}, {1, 15}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t root = ecs_new(world);
        if (dynamic) {
            ecs_add(world, root, DynamicTransform);
        }
        ecs_entity_t c1 = (kinds & 1)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);
        if (dynamic) {
            ecs_add(world, c1, DynamicTransform);
        }
        ecs_entity_t c2 = (kinds & 2)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);
        if (dynamic) {
            ecs_add(world, c2, DynamicTransform);
        }
        ecs_entity_t c3 = (kinds & 4)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);
        if (dynamic) {
            ecs_add(world, c3, DynamicTransform);
        }
        ecs_entity_t c4 = (kinds & 8)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);
        if (dynamic) {
            ecs_add(world, c4, DynamicTransform);
        }

        ecs_set(world, root, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, root, Rotation, {0.0f, 0.0f, 1.5707963f});
        ecs_set(world, c1, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, c1, Rotation, {0.0f, 0.0f, 0.0f});
        ecs_set(world, c1, Scale, {2.0f, 2.0f, 2.0f});
        ecs_set(world, c2, Position, {0.0f, 2.0f, 0.0f});
        ecs_set(world, c2, Rotation, {1.5707963f, 0.0f, 0.0f});
        ecs_set(world, c2, Scale, {1.0f, 1.0f, 1.0f});
        ecs_set(world, c3, Position, {0.0f, 0.0f, 3.0f});
        ecs_set(world, c3, Rotation, {0.0f, 1.5707963f, 0.0f});
        ecs_set(world, c3, Scale, {0.5f, 0.5f, 0.5f});
        ecs_set(world, c4, Position, {-1.0f, -1.0f, 0.0f});
        ecs_set(world, c4, Rotation, {0.0f, 0.0f, 1.5707963f});
        ecs_set(world, c4, Scale, {1.0f, 2.0f, 3.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, root, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, c1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                10.0f, 1.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
                8.0f, 0.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 0.0f, -0.5f, 0.0f,
                -0.5f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.5f, 0.0f, 0.0f,
                10.0f, 0.0f, 3.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c4, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, -2.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 3.0f, 0.0f,
                11.0f, -1.0f, 0.0f, 1.0f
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

        ecs_set(world, root, Position, {0.0f, 5.0f, 0.0f});
        ecs_set(world, root, Rotation, {0.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, root, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 5.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 2.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                1.0f, 5.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, -1.0f, 0.0f, 0.0f,
                0.0f, 7.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 0.0f, -0.5f, 0.0f,
                0.0f, 0.5f, 0.0f, 0.0f,
                0.5f, 0.0f, 0.0f, 0.0f,
                0.0f, 5.0f, 3.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c4, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 3.0f, 0.0f,
                -1.0f, 4.0f, 0.0f, 1.0f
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

        ecs_set(world, c2, Position, {4.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, root, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 5.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 2.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                1.0f, 5.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, -1.0f, 0.0f, 0.0f,
                4.0f, 5.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 0.0f, -0.5f, 0.0f,
                0.0f, 0.5f, 0.0f, 0.0f,
                0.5f, 0.0f, 0.0f, 0.0f,
                0.0f, 5.0f, 3.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c4, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 3.0f, 0.0f,
                -1.0f, 4.0f, 0.0f, 1.0f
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

void Siblings_same_table_w_grandchildren(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 127}, {1, 0}, {1, 127}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t root = ecs_new(world);
        if (dynamic) {
            ecs_add(world, root, DynamicTransform);
        }
        ecs_entity_t c1 = (kinds & 1)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);
        if (dynamic) {
            ecs_add(world, c1, DynamicTransform);
        }
        ecs_entity_t c2 = (kinds & 2)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);
        if (dynamic) {
            ecs_add(world, c2, DynamicTransform);
        }
        ecs_entity_t c3 = (kinds & 4)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);
        if (dynamic) {
            ecs_add(world, c3, DynamicTransform);
        }
        ecs_entity_t g1 = (kinds & 8)
            ? ecs_new_w_parent(world, c1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, c1);
        if (dynamic) {
            ecs_add(world, g1, DynamicTransform);
        }
        ecs_entity_t g2a = (kinds & 16)
            ? ecs_new_w_parent(world, c2, NULL)
            : ecs_new_w_pair(world, EcsChildOf, c2);
        if (dynamic) {
            ecs_add(world, g2a, DynamicTransform);
        }
        ecs_entity_t g2b = (kinds & 32)
            ? ecs_new_w_parent(world, c2, NULL)
            : ecs_new_w_pair(world, EcsChildOf, c2);
        if (dynamic) {
            ecs_add(world, g2b, DynamicTransform);
        }
        ecs_entity_t g3 = (kinds & 64)
            ? ecs_new_w_parent(world, c3, NULL)
            : ecs_new_w_pair(world, EcsChildOf, c3);
        if (dynamic) {
            ecs_add(world, g3, DynamicTransform);
        }

        ecs_set(world, root, Position, {5.0f, 0.0f, 0.0f});
        ecs_set(world, root, Rotation, {0.0f, 0.0f, 1.5707963f});
        ecs_set(world, c1, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, c1, Scale, {2.0f, 2.0f, 2.0f});
        ecs_set(world, c2, Position, {0.0f, 1.0f, 0.0f});
        ecs_set(world, c2, Scale, {1.0f, 3.0f, 1.0f});
        ecs_set(world, c3, Position, {0.0f, 0.0f, 1.0f});
        ecs_set(world, c3, Scale, {0.5f, 0.5f, 0.5f});
        ecs_set(world, g1, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, g2a, Position, {0.0f, 1.0f, 0.0f});
        ecs_set(world, g2b, Position, {0.0f, 0.0f, 1.0f});
        ecs_set(world, g3, Position, {2.0f, 2.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, root, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, c1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                5.0f, 1.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -3.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                4.0f, 0.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 0.5f, 0.0f, 0.0f,
                -0.5f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 0.5f, 0.0f,
                5.0f, 0.0f, 1.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, g1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                5.0f, 3.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, g2a, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -3.0f, 0.0f, 0.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, g2b, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -3.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                4.0f, 0.0f, 1.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, g3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 0.5f, 0.0f, 0.0f,
                -0.5f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 0.5f, 0.0f,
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

        ecs_set(world, root, Position, {0.0f, 0.0f, 7.0f});
        ecs_set(world, root, Rotation, {1.5707963f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, root, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, -1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 7.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                0.0f, -2.0f, 0.0f, 0.0f,
                1.0f, 0.0f, 7.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 3.0f, 0.0f,
                0.0f, -1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 8.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.5f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 0.5f, 0.0f,
                0.0f, -0.5f, 0.0f, 0.0f,
                0.0f, -1.0f, 7.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, g1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                0.0f, -2.0f, 0.0f, 0.0f,
                3.0f, 0.0f, 7.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, g2a, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 3.0f, 0.0f,
                0.0f, -1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 11.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, g2b, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 3.0f, 0.0f,
                0.0f, -1.0f, 0.0f, 0.0f,
                0.0f, -1.0f, 8.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, g3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.5f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 0.5f, 0.0f,
                0.0f, -0.5f, 0.0f, 0.0f,
                1.0f, -1.0f, 8.0f, 1.0f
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

        ecs_set(world, c2, Position, {3.0f, 0.0f, 0.0f});
        ecs_set(world, c2, Scale, {2.0f, 1.0f, 1.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, root, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, -1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 7.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                0.0f, -2.0f, 0.0f, 0.0f,
                1.0f, 0.0f, 7.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, -1.0f, 0.0f, 0.0f,
                3.0f, 0.0f, 7.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.5f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 0.5f, 0.0f,
                0.0f, -0.5f, 0.0f, 0.0f,
                0.0f, -1.0f, 7.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, g1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                0.0f, -2.0f, 0.0f, 0.0f,
                3.0f, 0.0f, 7.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, g2a, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, -1.0f, 0.0f, 0.0f,
                3.0f, 0.0f, 8.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, g2b, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, -1.0f, 0.0f, 0.0f,
                3.0f, -1.0f, 7.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, g3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.5f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 0.5f, 0.0f,
                0.0f, -0.5f, 0.0f, 0.0f,
                1.0f, -1.0f, 8.0f, 1.0f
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

void Siblings_interleaved_tables(void) {
    const int32_t modes[4][2] = {{0, 63}, {0, 0}, {1, 63}, {1, 0}};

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
        ecs_entity_t p1c1 = (kinds & 1)
            ? ecs_new_w_parent(world, p1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, p1);
        if (dynamic) {
            ecs_add(world, p1c1, DynamicTransform);
        }
        ecs_entity_t p2c1 = (kinds & 2)
            ? ecs_new_w_parent(world, p2, NULL)
            : ecs_new_w_pair(world, EcsChildOf, p2);
        if (dynamic) {
            ecs_add(world, p2c1, DynamicTransform);
        }
        ecs_entity_t p1c2 = (kinds & 4)
            ? ecs_new_w_parent(world, p1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, p1);
        if (dynamic) {
            ecs_add(world, p1c2, DynamicTransform);
        }
        ecs_entity_t p2c2 = (kinds & 8)
            ? ecs_new_w_parent(world, p2, NULL)
            : ecs_new_w_pair(world, EcsChildOf, p2);
        if (dynamic) {
            ecs_add(world, p2c2, DynamicTransform);
        }
        ecs_entity_t p1c3 = (kinds & 16)
            ? ecs_new_w_parent(world, p1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, p1);
        if (dynamic) {
            ecs_add(world, p1c3, DynamicTransform);
        }
        ecs_entity_t p2c3 = (kinds & 32)
            ? ecs_new_w_parent(world, p2, NULL)
            : ecs_new_w_pair(world, EcsChildOf, p2);
        if (dynamic) {
            ecs_add(world, p2c3, DynamicTransform);
        }

        ecs_set(world, p1, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, p2, Position, {0.0f, 10.0f, 0.0f});
        ecs_set(world, p2, Rotation, {0.0f, 0.0f, 1.5707963f});
        ecs_set(world, p1c1, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, p2c1, Position, {2.0f, 0.0f, 0.0f});
        ecs_set(world, p1c2, Position, {0.0f, 3.0f, 0.0f});
        ecs_set(world, p2c2, Position, {0.0f, 4.0f, 0.0f});
        ecs_set(world, p1c3, Position, {0.0f, 0.0f, 5.0f});
        ecs_set(world, p2c3, Position, {0.0f, 0.0f, 6.0f});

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
        {
            const WorldTransform *t = ecs_get(world, p1c1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                11.0f, 0.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p2c1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 12.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p1c2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 3.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p2c2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -4.0f, 10.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p1c3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 5.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p2c3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 10.0f, 6.0f, 1.0f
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

        ecs_set(world, p2, Position, {0.0f, 20.0f, 0.0f});
        ecs_set(world, p2, Rotation, {0.0f, 0.0f, -1.5707963f});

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
                0.0f, -1.0f, 0.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, p1c1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                11.0f, 0.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p2c1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, -1.0f, 0.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 18.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p1c2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 3.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p2c2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, -1.0f, 0.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                4.0f, 20.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p1c3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 0.0f, 5.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p2c3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, -1.0f, 0.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 6.0f, 1.0f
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

        ecs_set(world, p1, Position, {-10.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -10.0f, 0.0f, 0.0f, 1.0f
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
                0.0f, -1.0f, 0.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, p1c1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -9.0f, 0.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p2c1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, -1.0f, 0.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 18.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p1c2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -10.0f, 3.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p2c2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, -1.0f, 0.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                4.0f, 20.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p1c3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -10.0f, 0.0f, 5.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p2c3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, -1.0f, 0.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 6.0f, 1.0f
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

        ecs_set(world, p2c2, Position, {1.0f, 1.0f, 1.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, p1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -10.0f, 0.0f, 0.0f, 1.0f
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
                0.0f, -1.0f, 0.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, p1c1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -9.0f, 0.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p2c1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, -1.0f, 0.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 18.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p1c2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -10.0f, 3.0f, 0.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p2c2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, -1.0f, 0.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 19.0f, 1.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p1c3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                -10.0f, 0.0f, 5.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, p2c3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, -1.0f, 0.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 20.0f, 6.0f, 1.0f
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

void Siblings_mixed_transformable(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 255}, {1, 0}, {1, 255}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t root = ecs_new(world);
        if (dynamic) {
            ecs_add(world, root, DynamicTransform);
        }
        ecs_entity_t c1 = (kinds & 1)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);
        if (dynamic) {
            ecs_add(world, c1, DynamicTransform);
        }
        ecs_entity_t c2 = (kinds & 2)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);
        if (dynamic) {
            ecs_add(world, c2, DynamicTransform);
        }
        ecs_entity_t c3 = (kinds & 4)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);
        if (dynamic) {
            ecs_add(world, c3, DynamicTransform);
        }
        ecs_entity_t c4 = (kinds & 8)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);
        if (dynamic) {
            ecs_add(world, c4, DynamicTransform);
        }
        ecs_entity_t c5 = (kinds & 16)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);
        if (dynamic) {
            ecs_add(world, c5, DynamicTransform);
        }
        ecs_entity_t g2 = (kinds & 32)
            ? ecs_new_w_parent(world, c2, NULL)
            : ecs_new_w_pair(world, EcsChildOf, c2);
        if (dynamic) {
            ecs_add(world, g2, DynamicTransform);
        }
        ecs_entity_t g3 = (kinds & 64)
            ? ecs_new_w_parent(world, c3, NULL)
            : ecs_new_w_pair(world, EcsChildOf, c3);
        if (dynamic) {
            ecs_add(world, g3, DynamicTransform);
        }
        ecs_entity_t g4 = (kinds & 128)
            ? ecs_new_w_parent(world, c4, NULL)
            : ecs_new_w_pair(world, EcsChildOf, c4);
        if (dynamic) {
            ecs_add(world, g4, DynamicTransform);
        }

        ecs_set(world, root, Position, {3.0f, 0.0f, 0.0f});
        ecs_set(world, root, Rotation, {0.0f, 0.0f, 1.5707963f});
        ecs_set(world, c1, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, c3, Position, {0.0f, 1.0f, 0.0f});
        ecs_set(world, c5, Position, {0.0f, 0.0f, 1.0f});
        ecs_set(world, g2, Position, {1.0f, 1.0f, 0.0f});
        ecs_set(world, g3, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, g4, Position, {2.0f, 0.0f, 0.0f});
        ecs_set(world, g4, Rotation, {1.5707963f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, root, WorldTransform);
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
        {
            const WorldTransform *t = ecs_get(world, c1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                3.0f, 1.0f, 0.0f, 1.0f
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
        test_assert(!ecs_has(world, c2, WorldTransform));
        {
            const WorldTransform *t = ecs_get(world, c3, WorldTransform);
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
        test_assert(!ecs_has(world, c4, WorldTransform));
        {
            const WorldTransform *t = ecs_get(world, c5, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                3.0f, 0.0f, 1.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, g2, WorldTransform);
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
        {
            const WorldTransform *t = ecs_get(world, g3, WorldTransform);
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
        {
            const WorldTransform *t = ecs_get(world, g4, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
                3.0f, 2.0f, 0.0f, 1.0f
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

        ecs_set(world, root, Position, {0.0f, 0.0f, 4.0f});
        ecs_set(world, root, Rotation, {0.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, root, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 0.0f, 4.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 0.0f, 4.0f, 1.0f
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
        test_assert(!ecs_has(world, c2, WorldTransform));
        {
            const WorldTransform *t = ecs_get(world, c3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 1.0f, 4.0f, 1.0f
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
        test_assert(!ecs_has(world, c4, WorldTransform));
        {
            const WorldTransform *t = ecs_get(world, c5, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, g2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 1.0f, 4.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, g3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 1.0f, 4.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, g4, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, -1.0f, 0.0f, 0.0f,
                2.0f, 0.0f, 4.0f, 1.0f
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

        ecs_set(world, c3, Position, {0.0f, 2.0f, 0.0f});
        ecs_set(world, c3, Scale, {2.0f, 2.0f, 2.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, root, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 0.0f, 4.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, c1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 0.0f, 4.0f, 1.0f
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
        test_assert(!ecs_has(world, c2, WorldTransform));
        {
            const WorldTransform *t = ecs_get(world, c3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 2.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                0.0f, 2.0f, 4.0f, 1.0f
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
        test_assert(!ecs_has(world, c4, WorldTransform));
        {
            const WorldTransform *t = ecs_get(world, c5, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, g2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 1.0f, 4.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, g3, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 2.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                2.0f, 2.0f, 4.0f, 1.0f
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
            const WorldTransform *t = ecs_get(world, g4, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, -1.0f, 0.0f, 0.0f,
                2.0f, 0.0f, 4.0f, 1.0f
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
