#include <box.h>
#include <bake_test.h>
#include <math.h>

void Update_update_middle(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 63}, {1, 0}, {1, 63}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t root = ecs_new(world);
        if (dynamic) {
            ecs_add(world, root, DynamicTransform);
        }
        ecs_entity_t a = (kinds & 1)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);
        if (dynamic) {
            ecs_add(world, a, DynamicTransform);
        }
        ecs_entity_t b = (kinds & 2)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);
        if (dynamic) {
            ecs_add(world, b, DynamicTransform);
        }
        ecs_entity_t a1 = (kinds & 4)
            ? ecs_new_w_parent(world, a, NULL)
            : ecs_new_w_pair(world, EcsChildOf, a);
        if (dynamic) {
            ecs_add(world, a1, DynamicTransform);
        }
        ecs_entity_t a2 = (kinds & 8)
            ? ecs_new_w_parent(world, a, NULL)
            : ecs_new_w_pair(world, EcsChildOf, a);
        if (dynamic) {
            ecs_add(world, a2, DynamicTransform);
        }
        ecs_entity_t a1x = (kinds & 16)
            ? ecs_new_w_parent(world, a1, NULL)
            : ecs_new_w_pair(world, EcsChildOf, a1);
        if (dynamic) {
            ecs_add(world, a1x, DynamicTransform);
        }
        ecs_entity_t b1 = (kinds & 32)
            ? ecs_new_w_parent(world, b, NULL)
            : ecs_new_w_pair(world, EcsChildOf, b);
        if (dynamic) {
            ecs_add(world, b1, DynamicTransform);
        }

        ecs_set(world, root, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, root, Rotation, {0.0f, 0.0f, 1.5707963f});
        ecs_set(world, a, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, b, Position, {0.0f, 1.0f, 0.0f});
        ecs_set(world, a1, Position, {2.0f, 0.0f, 0.0f});
        ecs_set(world, a1, Scale, {2.0f, 2.0f, 2.0f});
        ecs_set(world, a2, Position, {0.0f, 0.0f, 1.0f});
        ecs_set(world, a1x, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, b1, Position, {1.0f, 0.0f, 0.0f});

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
            const WorldTransform *t = ecs_get(world, a, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, b, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                9.0f, 0.0f, 0.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, a1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, a2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                10.0f, 1.0f, 1.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, a1x, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                10.0f, 5.0f, 0.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, b1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                9.0f, 1.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_set(world, a, Position, {1.0f, 0.0f, 5.0f});
        ecs_set(world, a, Rotation, {1.5707963f, 0.0f, 0.0f});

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
            const WorldTransform *t = ecs_get(world, a, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
                10.0f, 1.0f, 5.0f, 1.0f
            };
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
                9.0f, 0.0f, 0.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, a1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                2.0f, 0.0f, 0.0f, 0.0f,
                10.0f, 3.0f, 5.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, a2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
                11.0f, 1.0f, 5.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, a1x, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                2.0f, 0.0f, 0.0f, 0.0f,
                10.0f, 5.0f, 5.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, b1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                9.0f, 1.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_set(world, a, Position, {3.0f, 0.0f, 0.0f});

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
            const WorldTransform *t = ecs_get(world, a, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, b, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                9.0f, 0.0f, 0.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, a1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                2.0f, 0.0f, 0.0f, 0.0f,
                10.0f, 5.0f, 0.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, a2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
                11.0f, 3.0f, 0.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, a1x, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                2.0f, 0.0f, 0.0f, 0.0f,
                10.0f, 7.0f, 0.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, b1, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                9.0f, 1.0f, 0.0f, 1.0f
            };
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

void Update_update_leaf(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 7}, {1, 0}, {1, 7}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t root = ecs_new(world);
        if (dynamic) {
            ecs_add(world, root, DynamicTransform);
        }
        ecs_entity_t c = (kinds & 1)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);
        if (dynamic) {
            ecs_add(world, c, DynamicTransform);
        }
        ecs_entity_t leaf = (kinds & 2)
            ? ecs_new_w_parent(world, c, NULL)
            : ecs_new_w_pair(world, EcsChildOf, c);
        if (dynamic) {
            ecs_add(world, leaf, DynamicTransform);
        }
        ecs_entity_t leaf2 = (kinds & 4)
            ? ecs_new_w_parent(world, c, NULL)
            : ecs_new_w_pair(world, EcsChildOf, c);
        if (dynamic) {
            ecs_add(world, leaf2, DynamicTransform);
        }

        ecs_set(world, root, Position, {1.0f, 2.0f, 3.0f});
        ecs_set(world, root, Scale, {2.0f, 2.0f, 2.0f});
        ecs_set(world, c, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, c, Rotation, {0.0f, 0.0f, 1.5707963f});
        ecs_set(world, leaf, Position, {0.0f, 1.0f, 0.0f});
        ecs_set(world, leaf2, Position, {0.0f, 0.0f, 1.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, root, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 2.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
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
                0.0f, 2.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                3.0f, 2.0f, 3.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, leaf, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, leaf2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                3.0f, 2.0f, 5.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_set(world, leaf, Position, {3.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, root, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 2.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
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
                0.0f, 2.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                3.0f, 2.0f, 3.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, leaf, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                3.0f, 8.0f, 3.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, leaf2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                3.0f, 2.0f, 5.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_set(world, leaf, Rotation, {0.0f, 1.5707963f, 0.0f});
        ecs_set(world, leaf, Scale, {1.0f, 2.0f, 1.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, root, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 2.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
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
                0.0f, 2.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                3.0f, 2.0f, 3.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, leaf, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 0.0f, -2.0f, 0.0f,
                -4.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 2.0f, 0.0f, 0.0f,
                3.0f, 8.0f, 3.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, leaf2, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                3.0f, 2.0f, 5.0f, 1.0f
            };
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

void Update_per_entity_rs(void) {
    const int32_t modes[4][2] = {{0, 0}, {0, 7}, {1, 0}, {1, 7}};

    for (int32_t v = 0; v < 4; v ++) {
        bool dynamic = modes[v][0];
        int32_t kinds = modes[v][1];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t root = ecs_new(world);
        if (dynamic) {
            ecs_add(world, root, DynamicTransform);
        }
        ecs_entity_t child = (kinds & 1)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);
        if (dynamic) {
            ecs_add(world, child, DynamicTransform);
        }
        ecs_entity_t grandchild = (kinds & 2)
            ? ecs_new_w_parent(world, child, NULL)
            : ecs_new_w_pair(world, EcsChildOf, child);
        if (dynamic) {
            ecs_add(world, grandchild, DynamicTransform);
        }
        ecs_entity_t leaf = (kinds & 4)
            ? ecs_new_w_parent(world, grandchild, NULL)
            : ecs_new_w_pair(world, EcsChildOf, grandchild);
        if (dynamic) {
            ecs_add(world, leaf, DynamicTransform);
        }

        ecs_set(world, root, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, root, Rotation, {0.0f, 0.0f, 1.5707963f});
        ecs_set(world, child, Position, {2.0f, 0.0f, 0.0f});
        ecs_set(world, child, Scale, {2.0f, 1.0f, 0.5f});
        ecs_set(world, grandchild, Position, {0.0f, 1.0f, 0.0f});
        ecs_set(world, grandchild, Rotation, {1.5707963f, 0.0f, 0.0f});
        ecs_set(world, grandchild, Scale, {3.0f, 3.0f, 3.0f});
        ecs_set(world, leaf, Position, {1.0f, 1.0f, 1.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, root, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, child, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 0.5f, 0.0f,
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
        {
            const WorldTransform *t = ecs_get(world, grandchild, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 6.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.5f, 0.0f,
                3.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 2.0f, 0.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, leaf, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 6.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.5f, 0.0f,
                3.0f, 0.0f, 0.0f, 0.0f,
                3.0f, 8.0f, 1.5f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_set(world, child, Scale, {1.0f, 3.0f, 1.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, root, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, child, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -3.0f, 0.0f, 0.0f, 0.0f,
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
        {
            const WorldTransform *t = ecs_get(world, grandchild, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 3.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 3.0f, 0.0f,
                9.0f, 0.0f, 0.0f, 0.0f,
                -2.0f, 2.0f, 0.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, leaf, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 3.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 3.0f, 0.0f,
                9.0f, 0.0f, 0.0f, 0.0f,
                7.0f, 5.0f, 3.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_set(world, root, Rotation, {1.5707963f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, root, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, -1.0f, 0.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, child, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 3.0f, 0.0f,
                0.0f, -1.0f, 0.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, grandchild, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                3.0f, 0.0f, 0.0f, 0.0f,
                0.0f, -3.0f, 0.0f, 0.0f,
                0.0f, 0.0f, -9.0f, 0.0f,
                3.0f, 0.0f, 3.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, leaf, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                3.0f, 0.0f, 0.0f, 0.0f,
                0.0f, -3.0f, 0.0f, 0.0f,
                0.0f, 0.0f, -9.0f, 0.0f,
                6.0f, -3.0f, -6.0f, 1.0f
            };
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

void Update_child_before_parent(void) {
    const int32_t modes[2] = {0, 3};

    for (int32_t v = 0; v < 2; v ++) {
        int32_t kinds = modes[v];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t root = ecs_new(world);
        ecs_entity_t child = (kinds & 1)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);
        ecs_entity_t sibling = (kinds & 2)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);

        ecs_set(world, child, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, child, Rotation, {0.0f, 0.0f, 1.5707963f});
        ecs_set(world, sibling, Position, {0.0f, 1.0f, 0.0f});
        ecs_set(world, root, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, root, Rotation, {0.0f, 0.0f, 1.5707963f});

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
            const WorldTransform *t = ecs_get(world, child, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, -1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, sibling, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                9.0f, 0.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_set(world, child, Position, {2.0f, 0.0f, 0.0f});
        ecs_set(world, root, Position, {0.0f, 10.0f, 0.0f});
        ecs_set(world, root, Scale, {2.0f, 2.0f, 2.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, root, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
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
            const WorldTransform *t = ecs_get(world, child, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, -2.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                0.0f, 14.0f, 0.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, sibling, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                -2.0f, 10.0f, 0.0f, 1.0f
            };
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

void Update_leaf_before_root(void) {
    const int32_t modes[2] = {0, 3};

    for (int32_t v = 0; v < 2; v ++) {
        int32_t kinds = modes[v];

        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, BoxTransform);

        ecs_entity_t root = ecs_new(world);
        ecs_entity_t mid = (kinds & 1)
            ? ecs_new_w_parent(world, root, NULL)
            : ecs_new_w_pair(world, EcsChildOf, root);
        ecs_entity_t leaf = (kinds & 2)
            ? ecs_new_w_parent(world, mid, NULL)
            : ecs_new_w_pair(world, EcsChildOf, mid);

        ecs_set(world, leaf, Position, {0.0f, 1.0f, 0.0f});
        ecs_set(world, root, Position, {10.0f, 0.0f, 0.0f});
        ecs_set(world, root, Rotation, {0.0f, 0.0f, 1.5707963f});
        ecs_set(world, mid, Position, {1.0f, 0.0f, 0.0f});
        ecs_set(world, mid, Scale, {2.0f, 2.0f, 2.0f});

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
            const WorldTransform *t = ecs_get(world, mid, WorldTransform);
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
            const WorldTransform *t = ecs_get(world, leaf, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                8.0f, 1.0f, 0.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_set(world, leaf, Position, {0.0f, 0.0f, 3.0f});
        ecs_set(world, root, Position, {0.0f, 0.0f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, root, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 1.0f, 0.0f, 0.0f,
                -1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 0.0f, 0.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, mid, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, leaf, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 2.0f, 0.0f, 0.0f,
                -2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 2.0f, 0.0f,
                0.0f, 1.0f, 6.0f, 1.0f
            };
            mat4 matrix;
            box_transform_mat4(t, NULL, matrix);
            const float *m = &matrix[0][0];
            for (int i = 0; i < 16; i ++) {
                if (fabsf(m[i] - expect[i]) > 1e-3f) {
                    test_flt(m[i], expect[i]);
                }
            }
        }

        ecs_set(world, leaf, Rotation, {1.5707963f, 0.0f, 0.0f});
        ecs_set(world, root, Rotation, {0.0f, 1.5707963f, 0.0f});

        ecs_progress(world, 0);

        {
            const WorldTransform *t = ecs_get(world, root, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 0.0f, -1.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 0.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, mid, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 0.0f, -2.0f, 0.0f,
                0.0f, 2.0f, 0.0f, 0.0f,
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, -1.0f, 1.0f
            };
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
            const WorldTransform *t = ecs_get(world, leaf, WorldTransform);
            test_assert(t != NULL);
            const float expect[16] = {
                0.0f, 0.0f, -2.0f, 0.0f,
                2.0f, 0.0f, 0.0f, 0.0f,
                0.0f, -2.0f, 0.0f, 0.0f,
                6.0f, 0.0f, -1.0f, 1.0f
            };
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
