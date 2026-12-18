/**
 * @file ShadowSplits.c
 * @brief Tests for cascade splits, cascade fitting and the shadow settings of a View, without a
 * device.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "render.h"
#include <box_render_null.h>
#include "shadows.h"

void ShadowSplits_splits_uniform(void) {
    // lighting/shadows
    float splits[4];
    box_render_shadow_splits(1, 101, 0, 4, splits);
    test_flt(splits[0], 26);
    test_flt(splits[1], 51);
    test_flt(splits[2], 76);
    test_flt(splits[3], 101);
}

void ShadowSplits_splits_logarithmic(void) {
    // lighting/shadows
    float splits[3];
    box_render_shadow_splits(1, 1000, 1, 3, splits);
    test_assert(fabsf(splits[0] - 10) < 1e-3f);
    test_assert(fabsf(splits[1] - 100) < 1e-2f);
    test_flt(splits[2], 1000);
}

void ShadowSplits_splits_mix_by_lambda(void) {
    // lighting/shadows
    float splits[2];
    box_render_shadow_splits(1, 100, 0.5f, 2, splits);
    test_assert(fabsf(splits[0] - (0.5f * 10 + 0.5f * 50.5f)) < 1e-3f);
    test_flt(splits[1], 100);

    box_render_shadow_splits(1, 100, 0.7f, 2, splits);
    test_assert(fabsf(splits[0] - (0.7f * 10 + 0.3f * 50.5f)) < 1e-3f);
}

void ShadowSplits_splits_end_at_max_distance(void) {
    // lighting/shadows
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.5f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera, .lighting.enabled = true,
        .shadows = {.enabled = true, .cascades = 3, .max_distance = 50, .split_lambda = 0.5f,
            .resolution = 2048, .filter_size = 3}});
    ecs_progress(world, 0);
    box_render_sync(world);

    test_int(ecs_vec_count(&null->last.views), 1);
    const box_render_view_t *v = ecs_vec_first(&null->last.views);
    float expect[3];
    box_render_shadow_splits(0.5f, 50, 0.5f, 3, expect);
    test_bool(v->shadows.enabled, true);
    test_int(v->shadows.cascades, 3);
    test_flt(v->shadows.near_, 0.5f);
    test_flt(v->shadows.splits[0], expect[0]);
    test_flt(v->shadows.splits[1], expect[1]);
    test_flt(v->shadows.splits[2], 50);
    test_assert(v->shadows.splits[0] > 0.5f);
    test_assert(v->shadows.splits[1] > v->shadows.splits[0]);
    test_assert(v->shadows.splits[2] > v->shadows.splits[1]);

    ecs_fini(world);
    box_render_null_free(null);
}

void ShadowSplits_splits_end_at_camera_far(void) {
    // lighting/shadows
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .far_ = 30, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera, .lighting.enabled = true,
        .shadows = {.enabled = true, .cascades = 2, .max_distance = 200, .resolution = 2048,
            .filter_size = 3}});
    ecs_progress(world, 0);
    box_render_sync(world);

    test_int(ecs_vec_count(&null->last.views), 1);
    const box_render_view_t *v = ecs_vec_first(&null->last.views);
    test_bool(v->shadows.enabled, true);
    test_int(v->shadows.cascades, 2);
    test_flt(v->shadows.splits[1], 30);

    ecs_set(world, view, View, {.camera = camera, .lighting.enabled = true});
    ecs_progress(world, 0);
    box_render_sync(world);
    v = ecs_vec_first(&null->last.views);
    test_bool(v->shadows.enabled, false);

    ecs_fini(world);
    box_render_null_free(null);
}

void ShadowSplits_cascade_contains_slice(void) {
    // lighting/shadows
    Camera c = {.fov = 60, .near_ = 0.1f};
    mat4 camera, proj;
    float dir[3] = {0.3f, 0.8f, 0.5f};
    glm_vec3_normalize(dir);
    glm_mat4_identity(camera);
    glm_translate(camera, (vec3){5, 2, 3});
    glm_rotate_y(camera, 0.7f, camera);
    glm_rotate_x(camera, -0.3f, camera);
    box_camera_projection(&c, 160, 90, proj);
    box_render_cascade_t cascade;
    box_render_shadow_cascade(camera, proj, 5, 20, dir, 1024, 50, &cascade);
    test_assert(cascade.texel > 0);

    int32_t i;
    for (i = 0; i < 8; i ++) {
        float depth = i < 4 ? 5.0f : 20.0f;
        vec4 local = {
            (i & 1 ? 1.0f : -1.0f) * depth / proj[0][0],
            (i & 2 ? 1.0f : -1.0f) * depth / proj[1][1],
            -depth, 1
        };
        vec4 world, clip;
        glm_mat4_mulv(camera, local, world);
        glm_mat4_mulv(cascade.matrix, world, clip);
        test_assert(clip[0] > -1 && clip[0] < 1);
        test_assert(clip[1] > -1 && clip[1] < 1);
        test_assert(clip[2] > 0 && clip[2] < 1);
    }
}

void ShadowSplits_cascade_groups(void) {
    Camera c = {.ortho = true, .ortho_height = 100, .near_ = 1, .far_ = 300};
    box_render_view_shadows_t s = {.enabled = true, .near_ = 1,
        .cascades = 3, .splits = {20, 50, 240}};
    int32_t first[BOX_RENDER_SHADOW_CASCADES + 1];
    mat4 proj;
    box_camera_projection(&c, 160, 90, proj);
    test_int(box_render_shadow_groups(proj, &s, first), 2);
    test_int(first[0], 0);
    test_int(first[1], 2);
    test_int(first[2], 3);
    test_flt(s.splits[0], 20);
    c.ortho_height = 12;
    box_camera_projection(&c, 160, 90, proj);
    test_int(box_render_shadow_groups(proj, &s, first), 3);
    test_int(first[1], 1);
    s.splits[2] = 55;
    c.ortho_height = 180;
    box_camera_projection(&c, 160, 90, proj);
    test_int(box_render_shadow_groups(proj, &s, first), 1);
    test_int(first[1], 3);
    c.ortho = false;
    c.fov = 70;
    box_camera_projection(&c, 160, 90, proj);
    test_int(box_render_shadow_groups(proj, &s, first), 3);
    test_int(first[1], 1);
    test_int(first[2], 2);
    test_int(first[3], 3);
}

void ShadowSplits_cascade_snapped_to_texels(void) {
    // lighting/shadows
    Camera c = {.fov = 60, .near_ = 0.1f};
    mat4 a, b, proj;
    float dir[3] = {-0.4f, 0.7f, 0.2f};
    int32_t res = 2048;
    glm_vec3_normalize(dir);
    box_camera_projection(&c, 160, 90, proj);
    glm_mat4_identity(a);
    glm_translate(a, (vec3){1, 2, 3});
    glm_mat4_identity(b);
    glm_translate(b, (vec3){1.37f, 2.11f, 2.47f});
    glm_rotate_y(b, 0.25f, b);
    box_render_cascade_t ca, cb;
    box_render_shadow_cascade(a, proj, 1, 10, dir, res, 50, &ca);
    box_render_shadow_cascade(b, proj, 1, 10, dir, res, 50, &cb);
    test_flt(ca.texel, cb.texel);

    vec4 p = {2, 0, -3, 1}, pa, pb;
    glm_mat4_mulv(ca.matrix, p, pa);
    glm_mat4_mulv(cb.matrix, p, pb);
    test_assert(pa[0] != pb[0] || pa[1] != pb[1]);
    float dx = (pa[0] - pb[0]) * 0.5f * (float)res;
    float dy = (pa[1] - pb[1]) * 0.5f * (float)res;
    test_assert(fabsf(dx - roundf(dx)) < 0.02f);
    test_assert(fabsf(dy - roundf(dy)) < 0.02f);
}

void ShadowSplits_cascade_reversed_z(void) {
    // lighting/shadows
    Camera c = {.fov = 60, .near_ = 0.1f};
    mat4 camera, proj;
    float dir[3] = {0, 1, 0};
    glm_mat4_identity(camera);
    box_camera_projection(&c, 100, 100, proj);
    box_render_cascade_t cascade;
    box_render_shadow_cascade(camera, proj, 1, 10, dir, 512, 50, &cascade);

    vec4 low = {0, 0, -5, 1}, high = {0, 2, -5, 1}, cl, ch;
    glm_mat4_mulv(cascade.matrix, low, cl);
    glm_mat4_mulv(cascade.matrix, high, ch);
    test_assert(ch[2] > cl[2]);
    test_assert(cl[2] > 0);
    test_assert(ch[2] < 1);
}

void ShadowSplits_default_settings(void) {
    // lighting/shadows
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script_run(world, "defaults",
        "using box.view\n"
        "view { View: {} }\n"
        "shadowed { View: {shadows: {enabled: true}} }\n", NULL) == 0);

    const View *view = ecs_get(world, ecs_lookup(world, "view"), View);
    test_assert(view != NULL);
    test_bool(view->shadows.enabled, false);
    test_int(view->shadows.cascades, 4);
    test_int(view->shadows.resolution, 2048);
    test_flt(view->shadows.max_distance, 200);
    test_flt(view->shadows.split_lambda, 0.7f);
    test_flt(view->shadows.depth_bias, 2);
    test_flt(view->shadows.normal_offset, 2);
    test_int(view->shadows.filter_size, 3);
    test_flt(view->shadows.fade, 0.2f);
    test_flt(view->shadows.blend, 0.1f);
    const View *shadowed = ecs_get(world, ecs_lookup(world, "shadowed"), View);
    test_assert(shadowed != NULL);
    test_bool(shadowed->shadows.enabled, true);
    test_int(shadowed->shadows.cascades, 4);
    test_flt(shadowed->shadows.split_lambda, 0.7f);

    ecs_fini(world);
}
