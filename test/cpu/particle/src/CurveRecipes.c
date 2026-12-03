/**
 * @file CurveRecipes.c
 * @brief Tests for the curve recipes in test/assets/curves: every recipe loads, runs and logs
 * nothing, the mistakes of test/assets/curves/mistakes log the expected errors, and a script
 * reports only its first error.
 */

#include <box.h>
#include <bake_test.h>
#include <stdio.h>
#include <string.h>
#include "render.h"
#include <box_render_null.h>

/** Frame delta of the tests */
#define DELTA (0.1f)

/** Frames a recipe runs, three seconds so the bursts at 1.5 s and 2.5 s go off */
#define FRAMES (30)

/** Warnings and errors logged while capturing */
static char recipe_log[4096];

/** Log level before capturing */
static int32_t recipe_level;

/** Log function before capturing */
static ecs_os_api_log_t recipe_log_fn;

/** Whether the log was colored before capturing */
static bool recipe_colors;

/** Log function that keeps the warnings and errors.
 *
 * @param level The level
 * @param file The file
 * @param line The line
 * @param msg The message
 */
static void recipe_capture(
    int32_t level,
    const char *file,
    int32_t line,
    const char *msg)
{
    (void)file;
    (void)line;
    if (level <= -2 && strlen(recipe_log) + strlen(msg) + 2 < sizeof(recipe_log)) {
        strcat(recipe_log, msg);
        strcat(recipe_log, "\n");
    }
}

/** Start keeping the warnings and errors in recipe_log. */
static void log_begin(void)
{
    recipe_log[0] = '\0';
    recipe_level = ecs_log_set_level(-1);
    recipe_colors = ecs_log_enable_colors(false);
    recipe_log_fn = ecs_os_api.log_;
    ecs_os_api.log_ = recipe_capture;
}

/** Stop keeping the warnings and errors. */
static void log_end(void)
{
    ecs_os_api.log_ = recipe_log_fn;
    ecs_log_enable_colors(recipe_colors);
    ecs_log_set_level(recipe_level);
}

/** Check that the log holds a message.
 *
 * @param text The message
 */
static void logged(
    const char *text)
{
    if (!strstr(recipe_log, text)) {
        printf("expected '%s' in:\n%s", text, recipe_log);
        test_assert(false);
    }
}

/** A world that renders into a null backend, with recipes loaded and run */
typedef struct recipe_t {
    ecs_world_t *world;     /**< The world */
    box_render_null_t *null; /**< The backend */
} recipe_t;

/** Load recipes of test/assets/curves into one world and run FRAMES frames, keeping the log.
 *
 * @param r Receives the world
 * @param names File names of the recipes in test/assets/curves
 * @param count Number of recipes
 */
static void recipe_load(
    recipe_t *r,
    const char **names,
    int32_t count)
{
    int32_t i;
    r->world = ecs_init();
    ECS_IMPORT(r->world, BoxParticle);
    r->null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(r->null);
    box_render_set_backend(r->world, &backend);
    log_begin();
    for (i = 0; i < count; i ++) {
        char path[256];
        snprintf(path, sizeof(path), "test/assets/curves/%s", names[i]);
        char *file = box_app_locate(path);
        test_assert(ecs_script(r->world, { .filename = file }) != 0);
        ecs_os_free(file);
    }

    for (i = 0; i < FRAMES; i ++) {
        ecs_progress(r->world, DELTA);
        box_render_sync(r->world);
    }

    log_end();
}

/** Free the world of recipes.
 *
 * @param r The recipes
 */
static void recipe_fini(
    recipe_t *r)
{
    ecs_fini(r->world);
    box_render_null_free(r->null);
}

/** Check that an entity of a recipe has the component that holds its curves.
 *
 * @param r The recipes
 * @param entity Path of the entity of the recipe
 * @param component Path of the component, such as "box.particle.Curves"
 */
static void recipe_check(
    recipe_t *r,
    const char *entity,
    const char *component)
{
    ecs_entity_t e = ecs_lookup(r->world, entity);
    ecs_entity_t c = ecs_lookup(r->world, component);
    test_assert(e != 0);
    test_assert(c != 0);
    test_assert(ecs_has_id(r->world, e, c));
}

void CurveRecipes_recipes(void) {
    // particle/curve_docs
    const char *names[] = {
        "format.flecs", "fade.flecs", "puff.flecs", "spark.flecs", "flame.flecs",
        "burst.flecs", "pulse.flecs", "flicker.flecs", "random_size.flecs", "path.flecs",
        "ease.flecs"
    };
    recipe_t r;
    recipe_load(&r, names, 11);
    if (recipe_log[0]) {
        printf("recipes logged:\n%s", recipe_log);
    }

    test_str(recipe_log, "");
    recipe_check(&r, "smoke", "box.particle.Curves");
    recipe_check(&r, "fade", "box.particle.Curves");
    recipe_check(&r, "puff", "box.particle.Curves");
    recipe_check(&r, "spark", "box.particle.Curves");
    recipe_check(&r, "flame", "box.particle.Curves");
    recipe_check(&r, "burst", "box.particle.Motion");
    recipe_check(&r, "pulse", "box.particle.Timeline");
    recipe_check(&r, "campfire", "box.particle.Light");
    recipe_check(&r, "bubbles", "box.particle.Curves");
    recipe_check(&r, "vase_outer", "box.geometry.Path2D");
    recipe_check(&r, "tube_route", "box.geometry.Path3D");
    recipe_check(&r, "panel", "box.transition.Transition");
    test_assert(ecs_singleton_get(r.world, ParticleStats)->particles > 0);
    recipe_fini(&r);
}

void CurveRecipes_showcase(void) {
    // particle/curve_docs
    const char *names[] = {
        "showcase/campfire.flecs", "showcase/shockwave.flecs", "showcase/orb.flecs",
        "showcase/chimney.flecs"
    };
    recipe_t r;
    recipe_load(&r, names, 4);
    if (recipe_log[0]) {
        printf("showcase logged:\n%s", recipe_log);
    }

    test_str(recipe_log, "");
    recipe_check(&r, "campfire.flame", "box.particle.Light");
    recipe_check(&r, "campfire.embers", "box.particle.Motion");
    recipe_check(&r, "shockwave.core", "box.particle.Light");
    recipe_check(&r, "shockwave.dust", "box.particle.Motion");
    recipe_check(&r, "shockwave.debris", "box.particle.Collision");
    recipe_check(&r, "orb.halo", "box.particle.Timeline");
    recipe_check(&r, "orb.motes_front", "box.particle.Motion");
    recipe_check(&r, "chimney.smoke", "box.particle.Timeline");
    test_assert(ecs_singleton_get(r.world, ParticleStats)->particles > 0);
    recipe_fini(&r);
}

void CurveRecipes_mistakes(void) {
    // particle/curve_docs
    const char *names[] = {
        "mistakes/late.flecs", "mistakes/unordered.flecs", "mistakes/jump.flecs",
        "mistakes/lamp.flecs", "mistakes/still.flecs", "mistakes/seconds.flecs",
        "mistakes/two.flecs"
    };
    recipe_t r;
    recipe_load(&r, names, 7);
    logged("invalid ParticleCurves on late: size key 2: time 1.5 is "
        "outside of 0 to 1, drawn as the default of size");
    logged("invalid ParticleCurves on unordered: opacity key 2: time "
        "0.5 is not after time 0.6 of key 1, drawn as the default of opacity");
    logged("invalid ParticleCurves on jump: spin max_keys key 1: time 0 is "
        "not after time 0 of key 0, drawn as the default of spin");
    logged("invalid ParticleLight on lamp: curve max_keys is not allowed, a "
        "light has no random draw to blend two curves by, drawn as the default of curve");
    logged("invalid ParticleLight on still: curve has keys but period is "
        "0, set the seconds it spans with a period above 0, drawn as the default of curve");
    logged("invalid ParticleTimeline on seconds: rate key 1: time 2 is "
        "outside of 0 to 1, drawn as the default of rate");
    logged("invalid ParticleCurves on first: size key 2");
    test_assert(strstr(recipe_log, "on second:") == NULL);
    recipe_fini(&r);
}
