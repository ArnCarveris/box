/**
 * @file LightBake.c
 * @brief Tests for the baked lighting settings and the status the engine keeps next to them.
 */

#include <box.h>
#include <bake_test.h>
#include <stdlib.h>
#include <string.h>
#include "render.h"
#include "render_backend.h"
#include "bake.h"
#include "packet_probe.h"
#include "render_test.h"
#include "stats.h"
#include "gpu_probes.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

void LightBake_scene_renders_identically(void) {
    // baked_lighting/bake_settings
    unsigned char *images[2] = {NULL, NULL};
    int w[2] = {0, 0}, h[2] = {0, 0};
    int i;

    for (i = 0; i < 2; i ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);

        ecs_entity_t scene = ecs_new(world);
        ecs_set_ptr(world, scene, Scene, ecs_singleton_get(world, Scene)
            ? ecs_singleton_get(world, Scene) : &(Scene){0});
        if (i == 1) {
            ecs_set(world, scene, LightBake, {.bounces = 1, .compute = true});
        }

        ecs_entity_t camera = ecs_new_w_pair(world, EcsChildOf, scene);
        ecs_set(world, camera, Position, {0, 1, 6});
        ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
        ecs_entity_t view = ecs_new(world);
        ecs_set(world, view, View, {.camera = camera, .clear = {.enabled = true,
            .color = {10, 10, 20, 255}}, .lighting.enabled = true, .lighting.baked = true});
        ecs_entity_t floor = ecs_new_w_pair(world, EcsChildOf, scene);
        ecs_set(world, floor, Position, {0, -1, 0});
        ecs_set(world, floor, Box, {10, 0.2f, 10});
        ecs_set(world, floor, Rgb, {200, 200, 200});
        ecs_entity_t ball = ecs_new_w_pair(world, EcsChildOf, scene);
        ecs_set(world, ball, Position, {0, 0.5f, 0});
        ecs_set(world, ball, Rgb, {220, 60, 40});
        ecs_set(world, ball, Sphere, {.segments = 24, .smooth = true, .radius = 1});
        ecs_entity_t light = ecs_new_w_pair(world, EcsChildOf, scene);
        ecs_set(world, light, Position, {2, 3, 2});
        ecs_set(world, light, PointLight, {.intensity = 4 * GLM_PIf, .range = 12});
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Surface, {.width = 64, .height = 48, .write_to_file = "bake.png",
            .resolution_scale = 1});
        ecs_progress(world, 0);
        box_render_sync(world);

        char *path = flecs_asprintf("%s/bake.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
        int n = 0;
        images[i] = stbi_load(path, &w[i], &h[i], &n, 4);
        test_assert(images[i] != NULL);
        ecs_os_free(path);
        ecs_fini(world);
    }

    test_int(w[0], w[1]);
    test_int(h[0], h[1]);
    test_int(memcmp(images[0], images[1], (size_t)w[0] * (size_t)h[0] * 4), 0);

    stbi_image_free(images[0]);
    stbi_image_free(images[1]);
}

void LightBake_projected_anchor_not_baked(void) {
    // core_fixes/projection_position
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t scene = ecs_new(world);
    ecs_set_ptr(world, scene, Scene, ecs_singleton_get(world, Scene)
        ? ecs_singleton_get(world, Scene) : &(Scene){0});
    ecs_set(world, scene, LightBake, {.probe_spacing = 1, .bounds_padding = 0.5f,
        .capture_size = 8, .budget_ms = 0.001f, .bounces = 1, .compute = true});
    ecs_entity_t camera = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, camera, Position, {0, 1, 5});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera, .lighting.enabled = true,
        .lighting.baked = true});
    ecs_entity_t floor = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, floor, Position, {0, -0.1f, 0});
    ecs_set(world, floor, Box, {2, 0.2f, 2});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 32, .height = 24, .resolution_scale = 1});

    int32_t frame;
    const LightBakeStatus *status = NULL;
    for (frame = 0; frame < 1000; frame ++) {
        ecs_progress(world, 0);
        status = ecs_get(world, scene, LightBakeStatus);
        if (status->converged) {
            break;
        }
    }

    test_assert(status->converged);

    ecs_entity_t anchor = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, anchor, ProjectedAnchor, {
        .target = floor, .view = view, .offset = {0, 1.1f, 0}});
    ecs_set(world, anchor, Box, {0.5f, 0.5f, 0.5f});
    ecs_entity_t child = ecs_new_w_pair(world, EcsChildOf, anchor);
    ecs_set(world, child, Position, {0.5f, 0, 0});
    ecs_set(world, child, Box, {0.3f, 0.3f, 0.3f});
    for (frame = 0; frame < 5; frame ++) {
        ecs_set(world, camera, Position, {0.01f * (float)frame, 1, 5});
        ecs_progress(world, 0);
        status = ecs_get(world, scene, LightBakeStatus);
        test_assert(status->converged);
        test_assert(fabs(ecs_get(world, anchor, WorldTransform)->position[0]) < 1.0f);
    }

    ecs_entity_t plain = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, plain, Box, {0.5f, 0.5f, 0.5f});
    ecs_set(world, plain, Position, {0, 0, 0});
    ecs_progress(world, 0);
    status = ecs_get(world, scene, LightBakeStatus);
    test_bool(status->converged, false);

    ecs_fini(world);
}

/* A floor with an emissive box on it, its bake seen by a view of its scene. */
typedef struct lb_scene_t {
    ecs_world_t *world;
    ecs_entity_t scene;
    ecs_entity_t view;
    ecs_entity_t box;
} lb_scene_t;

static lb_scene_t lb_scene(
    bool headless,
    float budget_ms,
    int32_t bounces,
    bool compute,
    const char *file)
{
    lb_scene_t result = {0};
    ecs_world_t *world = result.world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_singleton_set(world, Scene, {.baked = true});
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = headless;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    result.scene = ecs_new(world);
    ecs_set_ptr(world, result.scene, Scene, ecs_singleton_get(world, Scene)
        ? ecs_singleton_get(world, Scene) : &(Scene){0});
    ecs_set(world, result.scene, LightBake, {.probe_spacing = 2, .bounds_padding = 1,
        .capture_size = 8, .budget_ms = budget_ms, .bounces = bounces, .compute = compute});
    ecs_entity_t camera = ecs_new_w_pair(world, EcsChildOf, result.scene);
    ecs_set(world, camera, Position, {0, 4, 10});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    result.view = ecs_new(world);
    ecs_set(world, result.view, View, {.camera = camera, .lighting.enabled = true,
        .lighting.baked = true});
    ecs_entity_t floor = ecs_new_w_pair(world, EcsChildOf, result.scene);
    ecs_set(world, floor, Position, {0, -0.1f, 0});
    ecs_set(world, floor, Box, {48, 0.2f, 4});
    result.box = ecs_new_w_pair(world, EcsChildOf, result.scene);
    ecs_set(world, result.box, Position, {-6, 0.5f, 0});
    ecs_set(world, result.box, Box, {1, 1, 1});
    ecs_set(world, result.box, Emissive, {.strength = 2, .color = {255, 200, 100}});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.texture = e, .width = 64, .height = 48,
        .write_to_file = ECS_CONST_CAST(char*, file), .resolution_scale = 1});

    return result;
}

static void lb_set_compute(
    const lb_scene_t *s,
    bool compute)
{
    LightBake *bake = ecs_get_mut(s->world, s->scene, LightBake);
    bake->compute = compute;
    ecs_modified(s->world, s->scene, LightBake);
}

static void lb_frame(
    const lb_scene_t *s)
{
    ecs_progress(s->world, 0);
    box_render_sync(s->world);
}

static const LightBakeStatus* lb_status(
    const lb_scene_t *s)
{
    return ecs_get(s->world, s->scene, LightBakeStatus);
}

static const box_bake_volume_t* lb_volume(
    const lb_scene_t *s)
{
    const box_bake_volume_t *v = box_bake_find(box_bake_state(s->world), s->scene);
    test_assert(v != NULL);
    return v;
}

static void lb_converge(
    const lb_scene_t *s,
    int32_t max_frames)
{
    int32_t frames = 0;
    while (!lb_status(s)->converged && frames < max_frames) {
        lb_frame(s);
        frames ++;
    }

    test_bool(lb_status(s)->converged, true);
}

static unsigned char* lb_image(
    const lb_scene_t *s,
    const char *file,
    int *w,
    int *h)
{
    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(s->world, AppStatus)->tmp_dir,
        file);
    int n = 0;
    unsigned char *result = stbi_load(path, w, h, &n, 4);
    test_assert(result != NULL);
    ecs_os_free(path);
    return result;
}

static int lb_largest(
    const unsigned char *a,
    const unsigned char *b,
    int w,
    int h)
{
    int i, largest = 0;
    for (i = 0; i < w * h * 4; i ++) {
        if ((i & 3) != 3) {
            int d = abs((int)a[i] - (int)b[i]);
            largest = d > largest ? d : largest;
        }
    }

    return largest;
}

void LightBake_compute_off_holds_bake(void) {
    // baked_lighting/bake_settings
    lb_scene_t s = lb_scene(true, 2, 0, false, NULL);
    int32_t frame, i;
    for (frame = 0; frame < 10; frame ++) {
        lb_frame(&s);
        const LightBakeStatus *status = lb_status(&s);
        test_assert(status->probes > 0);
        test_int(status->baked, 0);
        test_int(status->pass, 0);
        test_bool(status->converged, false);
        test_bool(status->held, true);
    }

    lb_set_compute(&s, true);
    lb_converge(&s, 1000);
    LightBakeStatus converged = *lb_status(&s);
    test_assert(converged.probes > 50);
    test_bool(converged.held, false);

    for (i = 0; i < 4; i ++) {
        lb_set_compute(&s, i % 2 != 0);
        for (frame = 0; frame < 3; frame ++) {
            lb_frame(&s);
            const LightBakeStatus *status = lb_status(&s);
            test_bool(status->converged, true);
            test_bool(status->held, false);
            test_int(status->probes, converged.probes);
            test_int(status->baked, converged.baked);
            test_int(status->pass, converged.pass);
        }
    }

    lb_set_compute(&s, false);
    lb_frame(&s);
    test_bool(lb_status(&s)->converged, true);
    test_bool(lb_status(&s)->held, false);

    ecs_set(s.world, s.box, Position, {-3, 0.5f, 0});
    lb_frame(&s);
    LightBakeStatus held = *lb_status(&s);
    test_bool(held.converged, false);
    test_bool(held.held, true);
    test_int(held.probes, converged.probes);
    test_assert(held.baked < converged.baked);
    test_assert((converged.baked - held.baked) * 4 < converged.probes);
    for (frame = 0; frame < 10; frame ++) {
        lb_frame(&s);
        const LightBakeStatus *status = lb_status(&s);
        test_int(status->baked, held.baked);
        test_bool(status->converged, false);
        test_bool(status->held, true);
    }

    lb_set_compute(&s, true);
    lb_converge(&s, 1000);
    test_int(lb_status(&s)->baked, converged.baked);
    test_int(lb_status(&s)->probes, converged.probes);
    test_bool(lb_status(&s)->held, false);

    ecs_fini(s.world);
}

void LightBake_compute_on_resumes(void) {
    // baked_lighting/bake_settings
    lb_scene_t s[2];
    float (*sh[2])[BOX_RENDER_SH_COEFFICIENTS][4] = {NULL, NULL};
    int32_t i, j, k, c, probes = 0;

    for (i = 0; i < 2; i ++) {
        s[i] = lb_scene(false, 0.001f, 1, true, NULL);
        ecs_singleton_set(s[i].world, RenderSettings, {.in_flight = 2, .main_thread = true});
        if (i == 1) {
            int32_t frame;
            for (frame = 0; frame < 1000 && lb_status(&s[i])->baked < 3; frame ++) {
                lb_frame(&s[i]);
            }

            test_bool(lb_status(&s[i])->converged, false);
            lb_set_compute(&s[i], false);
            for (frame = 0; frame < 30; frame ++) {
                lb_frame(&s[i]);
            }

            test_bool(lb_status(&s[i])->converged, false);
            lb_set_compute(&s[i], true);
        }

        lb_converge(&s[i], 3000);
        test_bool(lb_status(&s[i])->held, false);
        lb_frame(&s[i]);
        const box_bake_volume_t *v = lb_volume(&s[i]);
        if (i == 0) {
            probes = v->probes;
        }

        test_int(v->probes, probes);
        sh[i] = ecs_os_calloc(probes * (int32_t)sizeof(sh[i][0]));
        for (j = 0; j < probes; j ++) {
            if (box_bake_valid(v, (uint32_t)j)) {
                test_assert(box_render_gpu_read_volume_sh(s[i].world, v->handle,
                    (uint32_t)v->display, (uint32_t)j, sh[i][j]));
            }
        }
    }

    float largest = 0, scale = 0;
    for (j = 0; j < probes; j ++) {
        for (k = 0; k < BOX_RENDER_SH_COEFFICIENTS; k ++) {
            for (c = 0; c < 3; c ++) {
                largest = glm_max(largest, fabsf(sh[0][j][k][c] - sh[1][j][k][c]));
                scale = glm_max(scale, fabsf(sh[0][j][k][c]));
            }
        }
    }

    test_assert(scale > 0);
    test_assert(largest <= scale * 0.01f);
    for (i = 0; i < 2; i ++) {
        ecs_os_free(sh[i]);
        ecs_fini(s[i].world);
    }
}

void LightBake_compute_off_still_applied(void) {
    // baked_lighting/bake_settings
    lb_scene_t s = lb_scene(true, 2, 0, true, "applied.png");
    int w[3] = {0}, h[3] = {0};
    unsigned char *images[3];
    lb_converge(&s, 1000);
    lb_frame(&s);
    images[0] = lb_image(&s, "applied.png", &w[0], &h[0]);

    lb_set_compute(&s, false);
    lb_frame(&s);
    lb_frame(&s);
    images[1] = lb_image(&s, "applied.png", &w[1], &h[1]);
    test_int(w[1], w[0]);
    test_int(h[1], h[0]);
    test_assert(lb_largest(images[0], images[1], w[0], h[0]) <= 1);

    View *view = ecs_get_mut(s.world, s.view, View);
    view->lighting.baked = false;
    ecs_modified(s.world, s.view, View);
    lb_frame(&s);
    lb_frame(&s);
    images[2] = lb_image(&s, "applied.png", &w[2], &h[2]);
    test_int(w[2], w[0]);
    test_int(h[2], h[0]);
    test_assert(lb_largest(images[0], images[2], w[0], h[0]) > 8);

    stbi_image_free(images[0]);
    stbi_image_free(images[1]);
    stbi_image_free(images[2]);
    ecs_fini(s.world);
}

void LightBake_compute_off_view_unbaked(void) {
    // baked_lighting/bake_settings
    lb_scene_t s = lb_scene(true, 2, 1, true, NULL);
    View *view = ecs_get_mut(s.world, s.view, View);
    view->lighting.baked = false;
    ecs_modified(s.world, s.view, View);
    lb_converge(&s, 1000);
    const LightBakeStatus *status = lb_status(&s);
    test_assert(status->probes > 0);
    test_assert(status->baked > 0);
    test_int(status->pass, 2);
    test_bool(status->held, false);
    test_int(box_render_bake_pending(s.world), 0);

    ecs_fini(s.world);
}

