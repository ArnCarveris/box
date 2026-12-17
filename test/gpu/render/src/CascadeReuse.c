/**
 * @file CascadeReuse.c
 * @brief Tests that the cascades keep their static casters in a cache, with the GPU backend: a
 * still scene renders none after its first frame, a caster that moves, appears or goes renders
 * only its region, a camera that moves renders only the strips its cascades scroll onto, a light
 * that turns renders the cascades again within the refresh budget, dynamic casters draw in every
 * frame and casters the wind moves by less than a fraction of a texel stay in the cache.
 *
 * The camera looks straight down from 10 units above a white floor lit by a sun that shines
 * straight down, into a 64x64 image: with the camera above x = 0, world x = -3 lands on pixel
 * column 15 and world x = 3 on column 48. A slab 5 units above x = -3, 1.5 units wide, shadows
 * the floor below it.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "render.h"
#include "gpu_probes.h"
#include "gpu_shadow.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#include <stb_image_write.h>

/** Edge in pixels of the images */
#define REUSE_SIZE (64)

/** The entities of the scene */
typedef struct reuse_scene_t {
    ecs_world_t *world;     /**< The world */
    ecs_entity_t camera;    /**< The camera */
    ecs_entity_t view;      /**< The view */
    ecs_entity_t sun;       /**< The directional light */
    ecs_entity_t floor;     /**< The floor */
    ecs_entity_t caster;    /**< The slab */
} reuse_scene_t;

/** What a frame rendered of the cascades of the view */
typedef struct reuse_frame_t {
    int32_t whole;          /**< Cascades whose cache rendered whole */
    int32_t kept;           /**< Cascades that kept their cache */
    int32_t draws;          /**< Draw calls of the shadow passes */
} reuse_frame_t;

/** Create the scene on the main thread without ambient light: a white rough floor, the slab, a
 * sun that shines straight down and a view with shadow settings.
 *
 * @param shadows The shadow settings of the view
 * @param out Receives the entities
 */
static void reuse_scene(
    const ShadowSettings *shadows,
    reuse_scene_t *out)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_singleton_set(world, AmbientLight, {.intensity = 0});
    out->floor = ecs_new(world);
    ecs_set(world, out->floor, Position, {0, -0.1f, 0});
    ecs_set(world, out->floor, Box, {40, 0.2f, 40});
    ecs_set(world, out->floor, Rgb, {255, 255, 255});
    ecs_set(world, out->floor, PbrMaterial, {.roughness = 1});
    out->caster = ecs_new(world);
    ecs_set(world, out->caster, Position, {-3, 5, 0});
    ecs_set(world, out->caster, Box, {1.5f, 0.2f, 1.5f});

    out->world = world;
    out->sun = ecs_new(world);
    ecs_set(world, out->sun, Rotation, {(float)GLM_PI_2, 0, 0});
    ecs_set(world, out->sun, DirectionalLight, {.intensity = GLM_PIf});
    out->camera = ecs_new(world);
    ecs_set(world, out->camera, Position, {0, 10, 0});
    ecs_set(world, out->camera, Rotation, {-(float)GLM_PI_2, 0, 0});
    ecs_set(world, out->camera, Camera, {.fov = 60, .near_ = 0.1f});
    out->view = ecs_new(world);
    ecs_add(world, out->view, View);
    View *v = ecs_get_mut(world, out->view, View);
    v->camera = out->camera;
    v->clear = (ClearSettings){.enabled = true, .color = {0, 0, 0, 255}};
    v->shadows = *shadows;
    ecs_modified(world, out->view, View);
}

/** Render a frame into an image file, or without an image, and read what it rendered of the
 * cascades of the view.
 *
 * @param s The scene
 * @param file Image file in the temporary folder, NULL for none
 * @param px Receives the RGBA pixels when file is set, freed with stbi_image_free
 * @return What the frame rendered
 */
static reuse_frame_t reuse_frame_to(
    const reuse_scene_t *s,
    const char *file,
    unsigned char **px)
{
    box_render_gpu_stats_t before, after;
    ecs_world_t *world = s->world;
    ecs_entity_t e = ecs_lookup(world, "capture");
    if (!e) {
        e = ecs_entity(world, { .name = "capture" });
    }

    if (file || !ecs_has(world, e, Surface)) {
        ecs_set(world, e, Surface, {.width = REUSE_SIZE, .height = REUSE_SIZE,
            .write_to_file = ECS_CONST_CAST(char*, file), .resolution_scale = 1});
    }

    test_assert(box_render_gpu_stats(world, &before));
    ecs_progress(world, 0);
    box_render_sync(world);
    test_assert(box_render_gpu_stats(world, &after));
    test_int(after.count.errors, 0);

    if (file) {
        char *path = flecs_asprintf("%s/%s",
            ecs_singleton_get(world, AppStatus)->tmp_dir, file);
        int w = 0, h = 0, n = 0;
        *px = stbi_load(path, &w, &h, &n, 4);
        test_assert(*px != NULL);
        test_int(w, REUSE_SIZE);
        test_int(h, REUSE_SIZE);
        ecs_os_free(path);
    }

    return (reuse_frame_t){
        .whole = (int32_t)(after.count.shadow_cascades - before.count.shadow_cascades),
        .kept = (int32_t)(after.count.shadow_cascades_kept - before.count.shadow_cascades_kept),
        .draws = (int32_t)(after.count.shadow_draws - before.count.shadow_draws)
    };
}

/** Render a frame without an image and read what it rendered of the cascades of the view.
 *
 * @param s The scene
 * @return What the frame rendered
 */
static reuse_frame_t reuse_frame(
    const reuse_scene_t *s)
{
    return reuse_frame_to(s, NULL, NULL);
}

/** Shadow settings with a number of cascades and a refresh budget.
 *
 * @param cascades Cascades
 * @param budget Cascades a frame renders again whole for a new light direction
 * @return The settings
 */
static ShadowSettings reuse_settings(
    int32_t cascades,
    int32_t budget)
{
    return (ShadowSettings){.enabled = true, .cascades = cascades, .resolution = 512,
        .max_distance = 30, .split_lambda = 0.7f, .depth_bias = 2, .normal_offset = 1.5f,
        .filter_size = 3, .refresh_budget = budget};
}

void CascadeReuse_static_scene_renders_no_casters(void) {
    // lighting/shadows
    reuse_scene_t s;
    unsigned char *px = NULL;
    int32_t i;
    ShadowSettings settings = reuse_settings(2, 2);
    reuse_scene(&settings, &s);
    reuse_frame_t f = reuse_frame(&s);
    test_int(f.whole, 2);
    test_int(f.kept, 0);
    test_assert(f.draws > 0);

    for (i = 0; i < 4; i ++) {
        f = reuse_frame_to(&s, "reuse_still.png", &px);
        test_int(f.whole, 0);
        test_int(f.kept, 2);
        test_int(f.draws, 0);
        test_assert(px[(32 * REUSE_SIZE + 48) * 4] > 200);
        test_assert(px[(32 * REUSE_SIZE + 15) * 4] < 30);
        stbi_image_free(px);
    }

    ecs_fini(s.world);
}

void CascadeReuse_projected_full_detail_casters(void) {
    reuse_scene_t s;
    unsigned char *px = NULL;
    ShadowSettings settings = reuse_settings(1, 1);
    settings.max_distance = 15;
    settings.resolution = 1024;
    reuse_scene(&settings, &s);
    for (int i = 0; i < 16; i ++) {
        ecs_entity_t e = ecs_new(s.world);
        ecs_set(s.world, e, Position, {3, 5, 0});
        ecs_set(s.world, e, Sphere, {.radius = 1, .segments = 32, .smooth = true});
    }

    reuse_frame(&s);
    box_render_cull_stats_t stats;
    test_assert(box_render_gpu_cull_frustum(s.world, s.view,
        BOX_GPU_CASCADE_STATIC(0, 0), &stats));
    test_int(stats.levels[0], 18);
    reuse_frame_to(&s, "reuse_projected.png", &px);
    test_assert(px[(32 * REUSE_SIZE + 48) * 4] < 30);
    test_assert(px[(32 * REUSE_SIZE + 32) * 4] > 200);
    stbi_image_free(px);
    ecs_fini(s.world);
}

void CascadeReuse_moved_caster_renders_its_region(void) {
    // lighting/shadows
    reuse_scene_t s;
    unsigned char *px = NULL;
    int32_t i, r, visible = 0;
    ShadowSettings settings = reuse_settings(1, 2);
    reuse_scene(&settings, &s);
    for (i = 0; i < 3; i ++) {
        ecs_entity_t e = ecs_new(s.world);
        ecs_set(s.world, e, Position, {0, 5, -3.0f + 3.0f * (float)i});
        ecs_set(s.world, e, Box, {1, 0.2f, 1});
    }

    reuse_frame(&s);
    reuse_frame(&s);

    // the slab moves from x = -3 to x = 3: only the floor and the slab around both places
    // render, not the three slabs at x = 0
    ecs_set(s.world, s.caster, Position, {3, 5, 0});
    reuse_frame_t f = reuse_frame_to(&s, "reuse_moved.png", &px);
    test_int(f.whole, 0);
    test_int(f.kept, 1);
    test_assert(f.draws > 0);
    test_assert(px[(32 * REUSE_SIZE + 48) * 4] < 30);
    test_assert(px[(32 * REUSE_SIZE + 15) * 4] > 200);
    stbi_image_free(px);
    for (r = 0; r < BOX_GPU_CASCADE_RECTS; r ++) {
        box_render_cull_stats_t one = {0};
        if (box_render_gpu_cull_frustum(s.world, s.view, BOX_GPU_CASCADE_STATIC(0, r), &one)) {
            test_assert(one.visible <= 2);
            visible += one.visible;
        }
    }

    test_assert(visible >= 2);
    test_assert(visible <= 3);

    f = reuse_frame(&s);
    test_int(f.whole, 0);
    test_int(f.draws, 0);

    ecs_fini(s.world);
}

void CascadeReuse_added_and_removed_casters(void) {
    // lighting/shadows
    reuse_scene_t s;
    unsigned char *px = NULL;
    ShadowSettings settings = reuse_settings(2, 2);
    reuse_scene(&settings, &s);
    reuse_frame(&s);
    reuse_frame(&s);

    ecs_entity_t e = ecs_new(s.world);
    ecs_set(s.world, e, Position, {3, 5, 0});
    ecs_set(s.world, e, Box, {1.5f, 0.2f, 1.5f});
    reuse_frame_t f = reuse_frame_to(&s, "reuse_added.png", &px);
    test_int(f.whole, 0);
    test_int(f.kept, 2);
    test_assert(px[(32 * REUSE_SIZE + 48) * 4] < 30);
    test_assert(px[(32 * REUSE_SIZE + 15) * 4] < 30);
    test_assert(px[(32 * REUSE_SIZE + 32) * 4] > 200);
    stbi_image_free(px);

    ecs_delete(s.world, s.caster);
    f = reuse_frame_to(&s, "reuse_removed.png", &px);
    test_int(f.whole, 0);
    test_int(f.kept, 2);
    test_assert(px[(32 * REUSE_SIZE + 48) * 4] < 30);
    test_assert(px[(32 * REUSE_SIZE + 15) * 4] > 200);
    stbi_image_free(px);

    f = reuse_frame(&s);
    test_int(f.whole, 0);
    test_int(f.draws, 0);

    ecs_fini(s.world);
}

void CascadeReuse_replaced_caster_renders_only_a_change(void) {
    // lighting/shadows
    reuse_scene_t s;
    unsigned char *px = NULL;
    ShadowSettings settings = reuse_settings(2, 2);
    reuse_scene(&settings, &s);
    reuse_frame(&s);
    reuse_frame(&s);

    // the slab is deleted and an identical one takes its place in the same frame: its shadow did
    // not change, so the cascades render nothing
    ecs_delete(s.world, s.caster);
    ecs_entity_t e = ecs_new(s.world);
    ecs_set(s.world, e, Position, {-3, 5, 0});
    ecs_set(s.world, e, Box, {1.5f, 0.2f, 1.5f});
    reuse_frame_t f = reuse_frame_to(&s, "reuse_replaced.png", &px);
    test_int(f.whole, 0);
    test_int(f.kept, 2);
    test_int(f.draws, 0);
    test_assert(px[(32 * REUSE_SIZE + 15) * 4] < 30);
    test_assert(px[(32 * REUSE_SIZE + 48) * 4] > 200);
    stbi_image_free(px);

    // a cylinder of the same size takes the place of the slab: its shadow differs, so its region
    // renders, and the corner of the slab the round shadow leaves is lit
    ecs_delete(s.world, e);
    e = ecs_new(s.world);
    ecs_set(s.world, e, Position, {-3, 5, 0});
    ecs_set(s.world, e, Cylinder, {.length = 0.2f, .radius = 0.75f});
    f = reuse_frame_to(&s, "reuse_cylinder.png", &px);
    test_int(f.whole, 0);
    test_int(f.kept, 2);
    test_assert(f.draws > 0);
    test_assert(px[(32 * REUSE_SIZE + 15) * 4] < 30);
    test_assert(px[(32 * REUSE_SIZE + 48) * 4] > 200);
    stbi_image_free(px);

    ecs_fini(s.world);
}

void CascadeReuse_many_changed_casters_render_their_cells(void) {
    // lighting/shadows
    reuse_scene_t s;
    unsigned char *px = NULL;
    int32_t i, r, visible = 0;
    ShadowSettings settings = reuse_settings(1, 2);
    reuse_scene(&settings, &s);
    reuse_frame(&s);
    reuse_frame(&s);

    // a hundred casters appear in a cluster at x = 3, more than a cascade merges one by one:
    // the cells they cover render, not the slab at x = -3
    for (i = 0; i < 100; i ++) {
        ecs_entity_t e = ecs_new(s.world);
        ecs_set(s.world, e, Position, {2.5f + 0.1f * (float)(i % 10), 5,
            -0.5f + 0.1f * (float)(i / 10)});
        ecs_set(s.world, e, Box, {0.12f, 0.1f, 0.12f});
    }

    reuse_frame_t f = reuse_frame_to(&s, "reuse_cells.png", &px);
    test_int(f.whole, 0);
    test_int(f.kept, 1);
    test_assert(px[(32 * REUSE_SIZE + 48) * 4] < 30);
    test_assert(px[(32 * REUSE_SIZE + 15) * 4] < 30);
    test_assert(px[(32 * REUSE_SIZE + 32) * 4] > 200);
    stbi_image_free(px);
    for (r = 0; r < BOX_GPU_CASCADE_RECTS; r ++) {
        box_render_cull_stats_t one = {0};
        if (box_render_gpu_cull_frustum(s.world, s.view, BOX_GPU_CASCADE_STATIC(0, r), &one)) {
            visible += one.visible;
        }
    }

    test_assert(visible >= 100);
    test_assert(visible <= 101);

    f = reuse_frame(&s);
    test_int(f.whole, 0);
    test_int(f.draws, 0);

    ecs_fini(s.world);
}

void CascadeReuse_camera_scroll_keeps_shadows(void) {
    // lighting/shadows
    reuse_scene_t s;
    unsigned char *px = NULL;
    int32_t i, k, step;
    ShadowSettings settings = reuse_settings(2, 2);
    reuse_scene(&settings, &s);
    ecs_set(s.world, s.floor, Box, {400, 0.2f, 40});
    ecs_delete(s.world, s.caster);
    for (i = -40; i <= 40; i ++) {
        ecs_entity_t e = ecs_new(s.world);
        ecs_set(s.world, e, Position, {4.0f * (float)i, 12, 0});
        ecs_set(s.world, e, Box, {1.5f, 0.2f, 1.5f});
    }

    reuse_frame(&s);
    reuse_frame(&s);

    // the camera moves 120 units along +x in steps of a unit, past the width of every cascade:
    // each slab above the camera shadows the floor on its column, the floor between them is lit
    float half = 10.0f * tanf(glm_rad(30));
    for (step = 1; step <= 120; step ++) {
        float x = (float)step;
        ecs_set(s.world, s.camera, Position, {x, 10, 0});
        if (step % 15) {
            reuse_frame_t f = reuse_frame(&s);
            test_int(f.whole, 0);
            test_int(f.kept, 2);
            continue;
        }

        reuse_frame_t f = reuse_frame_to(&s, "reuse_scroll.png", &px);
        test_int(f.whole, 0);
        test_int(f.kept, 2);
        for (k = -2; k <= 2; k ++) {
            float slab = 4.0f * ceilf(x / 4.0f) + 4.0f * (float)k;
            int32_t dark = (int32_t)((slab - x + half) / (2.0f * half) * REUSE_SIZE);
            int32_t lit = (int32_t)((slab + 2.0f - x + half) / (2.0f * half) * REUSE_SIZE);
            if (dark >= 2 && dark < REUSE_SIZE - 2) {
        test_assert(px[(32 * REUSE_SIZE + dark) * 4] < 30);
            }

            if (lit >= 2 && lit < REUSE_SIZE - 2) {
                test_assert(px[(32 * REUSE_SIZE + lit) * 4] > 200);
            }
        }

        stbi_image_free(px);
    }

    ecs_fini(s.world);
}

void CascadeReuse_camera_jump_keeps_shadows(void) {
    // lighting/shadows
    reuse_scene_t s;
    unsigned char *px = NULL;
    int32_t i, k, step;
    ShadowSettings settings = reuse_settings(2, 2);
    reuse_scene(&settings, &s);
    ecs_set(s.world, s.floor, Box, {400, 0.2f, 40});
    ecs_delete(s.world, s.caster);
    for (i = -40; i <= 40; i ++) {
        ecs_entity_t e = ecs_new(s.world);
        ecs_set(s.world, e, Position, {4.0f * (float)i, 12, 0});
        ecs_set(s.world, e, Box, {1.5f, 0.2f, 1.5f});
    }

    reuse_frame(&s);
    reuse_frame(&s);

    // the camera jumps along +x by a growing distance a frame, over half and past the whole width
    // of the cascades, so they scroll, render whole as the strips cover most of them, or move on
    float half = 10.0f * tanf(glm_rad(30)), x = 0;
    for (step = 1; step <= 12; step ++) {
        x += 1.3f * (float)step;
        ecs_set(s.world, s.camera, Position, {x, 10, 0});
        reuse_frame_t f = reuse_frame_to(&s, "reuse_jump.png", &px);
        test_int(f.whole + f.kept, 2);
        for (k = -2; k <= 2; k ++) {
            float slab = 4.0f * ceilf(x / 4.0f) + 4.0f * (float)k;
            int32_t dark = (int32_t)((slab - x + half) / (2.0f * half) * REUSE_SIZE);
            int32_t lit = (int32_t)((slab + 2.0f - x + half) / (2.0f * half) * REUSE_SIZE);
            if (dark >= 2 && dark < REUSE_SIZE - 2) {
        test_assert(px[(32 * REUSE_SIZE + dark) * 4] < 30);
            }

            if (lit >= 2 && lit < REUSE_SIZE - 2) {
                test_assert(px[(32 * REUSE_SIZE + lit) * 4] > 200);
            }
        }

        stbi_image_free(px);
    }

    ecs_fini(s.world);
}

void CascadeReuse_moving_light_within_budget(void) {
    // lighting/shadows
    reuse_scene_t s;
    unsigned char *px = NULL;
    int32_t i, c, budget;
    ShadowSettings settings = reuse_settings(3, 0);
    reuse_scene(&settings, &s);
    reuse_frame(&s);
    reuse_frame(&s);

    for (budget = 0; budget <= 3; budget ++) {
        int32_t refreshed[3] = {0};
        int32_t expect = budget ? budget : 3;
        View *v = ecs_get_mut(s.world, s.view, View);
        v->shadows.refresh_budget = budget;
        ecs_modified(s.world, s.view, View);
        for (i = 0; i < 6; i ++) {
            float angle = (float)GLM_PI_2 - 0.002f * (float)(budget * 6 + i + 1);
            ecs_set(s.world, s.sun, Rotation, {angle, 0, 0});
            reuse_frame_t f = reuse_frame_to(&s, "reuse_light.png", &px);
            test_int(f.whole, expect);
            test_int(f.kept, 3 - expect);
            test_assert(px[(32 * REUSE_SIZE + 15) * 4] < 30);
            test_assert(px[(32 * REUSE_SIZE + 48) * 4] > 200);
            stbi_image_free(px);
            for (c = 0; c < 3; c ++) {
                box_render_cull_stats_t one = {0};
                refreshed[c] += box_render_gpu_cull_frustum(s.world, s.view,
                    BOX_GPU_CASCADE_STATIC(c, 0), &one);
            }
        }

        if (budget == 1) {
            test_int(refreshed[0], 2);
            test_int(refreshed[1], 2);
            test_int(refreshed[2], 2);
        } else if (budget == 2) {
            test_int(refreshed[0], 6);
            test_int(refreshed[1], 3);
            test_int(refreshed[2], 3);
        } else {
            test_int(refreshed[0], 6);
            test_int(refreshed[1], 6);
            test_int(refreshed[2], 6);
        }
    }

    reuse_frame_t f = reuse_frame(&s);
    test_int(f.whole, 0);
    test_int(f.draws, 0);

    ecs_fini(s.world);
}

void CascadeReuse_invalidation_renders_all(void) {
    // lighting/shadows
    reuse_scene_t s;
    int32_t i;
    ShadowSettings settings = reuse_settings(2, 2);
    reuse_scene(&settings, &s);
    reuse_frame_t f = reuse_frame(&s);
    test_int(f.whole, 2);

    ecs_set(s.world, s.camera, Position, {1, 10, 0});
    f = reuse_frame(&s);
    test_int(f.whole, 0);
    test_int(f.kept, 2);

    ecs_set(s.world, s.camera, Camera, {.fov = 50, .near_ = 0.1f});
    f = reuse_frame(&s);
    test_int(f.whole, 2);
    f = reuse_frame(&s);
    test_int(f.whole, 0);

    for (i = 0; i < 4; i ++) {
        View *v = ecs_get_mut(s.world, s.view, View);
        if (i == 0) {
            v->shadows.max_distance = 40;
        } else if (i == 1) {
            v->shadows.split_lambda = 0.5f;
        } else if (i == 2) {
            v->shadows.resolution = 256;
        } else {
            v->shadows.min_caster_texels = 2;
        }

        ecs_modified(s.world, s.view, View);
        f = reuse_frame(&s);
        test_int(f.whole, 2);
        f = reuse_frame(&s);
        test_int(f.whole, 0);
        test_int(f.draws, 0);
    }

    ecs_fini(s.world);
}

void CascadeReuse_dynamic_casters_draw_every_frame(void) {
    // lighting/shadows
    reuse_scene_t s;
    int32_t i;
    ShadowSettings settings = reuse_settings(1, 2);
    reuse_scene(&settings, &s);
    ecs_set(s.world, ecs_new(s.world), MeshShader, {.wind = true});
    ecs_entity_t pole = ecs_new(s.world);
    ecs_set(s.world, pole, Position, {3, 1.5f, 0});
    ecs_set(s.world, pole, Box, {0.3f, 3, 0.3f});
    ecs_set(s.world, pole, WindSway, {.bend = 0.05f, .height = 3, .base = 0});
    ecs_singleton_set(s.world, Wind, {.direction = {1, 0}, .speed = 10, .gust = 0,
        .gust_scale = 20});
    ecs_entity_t mover = ecs_new(s.world);
    ecs_set(s.world, mover, Position, {0, 5, 3});
    ecs_set(s.world, mover, Box, {1, 0.2f, 1});
    ecs_add(s.world, mover, DynamicTransform);
    for (i = 0; i < 3; i ++) {
        reuse_frame(&s);
    }

    for (i = 0; i < 3; i ++) {
        box_render_cull_stats_t one = {0};
        reuse_frame_t f = reuse_frame(&s);
        test_int(f.whole, 0);
        test_int(f.kept, 1);
        test_assert(f.draws > 0);
        test_bool(box_render_gpu_cull_frustum(s.world, s.view, 0, &one), true);
        test_int(one.visible, 2);
        test_bool(box_render_gpu_cull_frustum(s.world, s.view, BOX_GPU_CASCADE_STATIC(0, 0),
            &one), false);
    }

    ecs_fini(s.world);
}

void CascadeReuse_cache_not_overwritten_by_other_view(void) {
    // lighting/shadows
    reuse_scene_t s;
    unsigned char *px = NULL;
    int32_t i;
    ShadowSettings settings = reuse_settings(1, 2);
    reuse_scene(&settings, &s);
    View *v = ecs_get_mut(s.world, s.view, View);
    v->order = 1;
    ecs_modified(s.world, s.view, View);

    // a view with shadows renders before it every frame, far from every caster, so the cascades
    // it renders hold no caster
    ecs_entity_t camera = ecs_new(s.world);
    ecs_set(s.world, camera, Position, {200, 10, 0});
    ecs_set(s.world, camera, Rotation, {-(float)GLM_PI_2, 0, 0});
    ecs_set(s.world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t other = ecs_new(s.world);
    ecs_add(s.world, other, View);
    v = ecs_get_mut(s.world, other, View);
    v->camera = camera;
    v->shadows.enabled = true;
    ecs_modified(s.world, other, View);

    // the cache of the view still holds the slab
    for (i = 0; i < 4; i ++) {
        reuse_frame_to(&s, "reuse_other.png", &px);
        test_assert(px[(32 * REUSE_SIZE + 48) * 4] > 200);
        test_assert(px[(32 * REUSE_SIZE + 15) * 4] < 30);
        stbi_image_free(px);
    }

    ecs_fini(s.world);
}

void CascadeReuse_calm_wind_casters_stay_cached(void) {
    // lighting/shadows
    reuse_scene_t s;
    unsigned char *px = NULL;
    int32_t i, phase;
    ShadowSettings settings = reuse_settings(1, 2);
    reuse_scene(&settings, &s);
    ecs_set(s.world, ecs_new(s.world), MeshShader, {.wind = true});
    ecs_entity_t pole = ecs_new(s.world);
    ecs_set(s.world, pole, Position, {3, 1.5f, 0});
    ecs_set(s.world, pole, Box, {1.5f, 3, 1.5f});
    ecs_set(s.world, pole, WindSway, {.bend = 0.05f, .height = 3, .base = 0});

    // a breeze moves the block by millimetres, less than a fraction of a texel: the cascade keeps
    // it in its cache; a strong wind moves it by decimetres: it draws in every frame; then the
    // breeze again: its region renders it back into the cache
    for (phase = 0; phase < 3; phase ++) {
        float speed = phase == 1 ? 10.0f : 0.04f;
        ecs_singleton_set(s.world, Wind, {.direction = {1, 0}, .speed = speed, .gust = 0,
            .gust_scale = 20});
        reuse_frame_t f = reuse_frame_to(&s, "reuse_calm.png", &px);
        test_int(f.whole, phase ? 0 : 1);
        test_assert(phase == 1 || f.draws > 0);
        test_assert(px[(32 * REUSE_SIZE + 48) * 4] < 30);
        test_assert(px[(32 * REUSE_SIZE + 32) * 4] > 200);
        stbi_image_free(px);
        for (i = 0; i < 3; i ++) {
            box_render_cull_stats_t one = {0};
            f = reuse_frame_to(&s, "reuse_calm.png", &px);
            test_int(f.whole, 0);
            test_int(f.kept, 1);
            test_assert(px[(32 * REUSE_SIZE + 48) * 4] < 30);
            test_assert(px[(32 * REUSE_SIZE + 32) * 4] > 200);
            stbi_image_free(px);
            bool dynamic = box_render_gpu_cull_frustum(s.world, s.view, 0, &one);
            test_bool(dynamic, phase == 1);
            if (phase == 1) {
                test_int(one.visible, 1);
                test_assert(f.draws > 0);
            } else {
                test_int(f.draws, 0);
            }
        }
    }

    ecs_fini(s.world);
}

void CascadeReuse_dynamic_caster_moves_with_still_camera(void) {
    // lighting/shadows
    reuse_scene_t s;
    unsigned char *px = NULL;
    int32_t i, step;
    ShadowSettings settings = reuse_settings(1, 2);
    reuse_scene(&settings, &s);
    ecs_add(s.world, s.caster, DynamicTransform);
    for (i = 0; i < 3; i ++) {
        reuse_frame(&s);
    }

    // the slab moves along x in every frame under a camera that does not, far enough from the
    // camera that it does not hide its shadow: the shadow is where the slab is now, and the floor
    // it left is lit
    float half = 10.0f * tanf(glm_rad(30));
    for (step = 0; step < 8; step ++) {
        box_render_cull_stats_t one = {0};
        float x = step < 4 ? -4.5f + 0.75f * (float)step : 2.25f + 0.75f * (float)(step - 4);
        float lit = x < 0 ? x + 4.0f : x - 4.0f;
        ecs_set(s.world, s.caster, Position, {x, 5, 0});
        reuse_frame_t f = reuse_frame_to(&s, "reuse_dynamic.png", &px);
        test_int(f.whole, 0);
        test_int(f.kept, 1);
        test_bool(box_render_gpu_cull_frustum(s.world, s.view, 0, &one), true);
        test_int(one.visible, 1);
        int32_t dark = (int32_t)((x + half) / (2.0f * half) * REUSE_SIZE);
        int32_t light = (int32_t)((lit + half) / (2.0f * half) * REUSE_SIZE);
        test_assert(px[(32 * REUSE_SIZE + dark) * 4] < 30);
        test_assert(px[(32 * REUSE_SIZE + light) * 4] > 200);
        stbi_image_free(px);
    }

    ecs_fini(s.world);
}

void CascadeReuse_unseen_caster_casts_into_refreshed_cache(void) {
    // lighting/shadows
    reuse_scene_t s;
    unsigned char *px = NULL;
    int32_t i;
    ShadowSettings settings = reuse_settings(1, 2);
    reuse_scene(&settings, &s);

    // a ball above the camera, which the view never draws, shadows the floor below it
    ecs_entity_t ball = ecs_new(s.world);
    ecs_set(s.world, ball, Position, {3, 11, 0});
    ecs_set(s.world, ball, Sphere, {.radius = 0.75f});
    for (i = 0; i < 80; i ++) {
        reuse_frame(&s);
    }

    // long after the view last drew it, the cache renders whole again and still holds it
    View *v = ecs_get_mut(s.world, s.view, View);
    v->shadows.max_distance = 35;
    ecs_modified(s.world, s.view, View);
    for (i = 0; i < 3; i ++) {
        reuse_frame_t f = reuse_frame_to(&s, "reuse_unseen.png", &px);
        test_int(f.whole, i ? 0 : 1);
        test_assert(px[(32 * REUSE_SIZE + 48) * 4] < 30);
        test_assert(px[(32 * REUSE_SIZE + 15) * 4] < 30);
        test_assert(px[(32 * REUSE_SIZE + 32) * 4] > 200);
        stbi_image_free(px);
    }

    ecs_fini(s.world);
}
