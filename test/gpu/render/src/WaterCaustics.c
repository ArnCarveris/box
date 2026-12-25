/**
 * @file WaterCaustics.c
 * @brief Tests for the caustics of a Water (WaterCaustics), checked on PNG captures.
 *
 * The cases look straight down from a camera 10 units above the water plane y = 0 into a square
 * capture of CAUSTICS_SIZE pixels, with a 60 degree field of view: +x runs to the right of the
 * image. A flat gray floor lies under clear water, lit by a dim ambient light and a sun that
 * comes down from +x at 45 degrees; a board above the water at the right edge of the view can
 * cast its shadow on the right half of the floor. The water is smooth, so the floor seen
 * through it is not blurred.
 */

#include <box.h>
#include <bake_test.h>
#include <stdlib.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

/** Edge of the square captures */
#define CAUSTICS_SIZE (128)

/** Height of the camera above the water */
#define CAUSTICS_EYE (10.0f)

/** Columns of the lit part of the floor, left of the shadow of the board */
#define CAUSTICS_LIT_FIRST (12)
#define CAUSTICS_LIT_LAST (54)

/** Columns of the part of the floor in the shadow of the board */
#define CAUSTICS_SHADOW_FIRST (76)
#define CAUSTICS_SHADOW_LAST (96)

/** Rows the statistics are taken over */
#define CAUSTICS_ROW_FIRST (16)
#define CAUSTICS_ROW_LAST (112)

/** Create a headless world that renders on the main thread with a sun from +x at 45 degrees, a
 * dim ambient light, a view with shadows and a gray floor at a depth below the water plane.
 *
 * @param floor_depth Depth of the top of the floor below y = 0
 * @param board Whether a board high above the water shades the right half of the floor
 * @return The world
 */
static ecs_world_t* caustics_world(
    float floor_depth,
    bool board)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_singleton_set(world, Scene, {0});
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_set(world, ecs_new(world), MeshShader, {.water = true});
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_singleton_set(world, AmbientLight, {.sky = {255, 255, 255}, .ground = {255, 255, 255},
        .intensity = 0.15f});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {GLM_PI_4f, -GLM_PI_2f, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = 2.0f});

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, CAUSTICS_EYE, 0});
    ecs_set(world, camera, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_add(world, view, View);
    View *v = ecs_get_mut(world, view, View);
    v->camera = camera;
    v->clear = (ClearSettings){.enabled = true, .color = {0, 0, 0, 255}};
    v->lighting.enabled = true;
    v->shadows.enabled = true;
    ecs_modified(world, view, View);

    ecs_entity_t floor = ecs_new(world);
    ecs_set(world, floor, Position, {0, -floor_depth - 0.1f, 0});
    ecs_set(world, floor, Box, {30, 0.2f, 30});
    ecs_set(world, floor, Rgb, {150, 150, 150});
    ecs_set(world, floor, PbrMaterial, {.metallic = 0, .roughness = 1});

    if (board) {
        /* x 3.5..7.5 at y 3, at the right edge of the view; its shadow falls on x 0..4 of
         * the floor */
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {5.5f, 3, 0});
        ecs_set(world, e, Box, {4, 0.2f, 30});
        ecs_set(world, e, Rgb, {100, 100, 100});
    }

    return world;
}

/** Add the water plane y = 0, a smooth 20x20 quad facing up that fills the capture, with a Water
 * so clear that the floor shows through almost untouched, without foam or refraction.
 *
 * @param world The world
 * @return The plane
 */
static ecs_entity_t caustics_plane(
    ecs_world_t *world)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, e, Quad, {20, 20});
    ecs_set(world, e, PbrMaterial, {.metallic = 0, .roughness = 0.05f});
    ecs_set(world, e, Water, {
        .shallow_color = {150, 150, 150},
        .deep_color = {150, 150, 150},
        .depth = 100,
        .visibility = 200,
        .absorption = {255, 255, 255},
        .refraction = 0,
        .foam_color = {255, 255, 255},
        .foam_width = 0,
        .foam_scale = 1
    });

    return e;
}

/** Render frames of 1/60 s into a capture without new device errors and load it.
 *
 * @param world The world
 * @param file Name of the PNG
 * @return The pixels, RGBA, freed with stbi_image_free
 */
static unsigned char* caustics_render(
    ecs_world_t *world,
    const char *file)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = CAUSTICS_SIZE, .height = CAUSTICS_SIZE,
        .write_to_file = ECS_CONST_CAST(char*, file), .resolution_scale = 1});

    box_render_gpu_stats_t before, after;
    bool started = box_render_gpu_stats(world, &before);
    int32_t i;
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_stats(world, &after), true);
    if (started) {
        test_int(after.count.errors, before.count.errors);
    } else {
        test_int(after.count.errors, 0);
    }

    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir, file);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, CAUSTICS_SIZE);
    test_int(h, CAUSTICS_SIZE);
    ecs_os_free(path);

    return px;
}

/** Brightness of a rectangle of a capture: the mean and the standard deviation of the sum of
 * red, green and blue.
 */
typedef struct caustics_stats_t {
    float mean;     /**< Mean brightness */
    float spread;   /**< Standard deviation of the brightness */
} caustics_stats_t;

/** Get the brightness of the columns of a capture over the rows the statistics are taken over.
 *
 * @param px The pixels
 * @param first First column
 * @param last Last column
 * @return The statistics
 */
static caustics_stats_t caustics_stats(
    const unsigned char *px,
    int32_t first,
    int32_t last)
{
    double sum = 0, squares = 0;
    int32_t x, y, count = 0;
    for (y = CAUSTICS_ROW_FIRST; y <= CAUSTICS_ROW_LAST; y ++) {
        for (x = first; x <= last; x ++) {
            const unsigned char *p = &px[(y * CAUSTICS_SIZE + x) * 4];
            double v = (double)p[0] + (double)p[1] + (double)p[2];
            sum += v;
            squares += v * v;
            count ++;
        }
    }

    double mean = sum / count;
    double variance = squares / count - mean * mean;

    return (caustics_stats_t){
        .mean = (float)mean, .spread = (float)sqrt(variance > 0 ? variance : 0) };
}

/** Get the largest difference of a channel of two captures.
 *
 * @param a The first capture
 * @param b The second capture
 * @return The difference, 0..255
 */
static int32_t caustics_difference(
    const unsigned char *a,
    const unsigned char *b)
{
    int32_t i, result = 0;
    for (i = 0; i < CAUSTICS_SIZE * CAUSTICS_SIZE * 4; i ++) {
        int32_t d = abs((int32_t)a[i] - (int32_t)b[i]);
        result = d > result ? d : result;
    }

    return result;
}

void WaterCaustics_lit_floor_varies(void) {
    ecs_world_t *world = caustics_world(0.5f, false);
    caustics_plane(world);
    unsigned char *plain = caustics_render(world, "caustics_plain.png");
    ecs_fini(world);

    world = caustics_world(0.5f, false);
    ecs_entity_t plane = caustics_plane(world);
    ecs_set(world, plane, WaterCaustics, {.strength = 1, .scale = 2, .speed = 0.5f,
        .depth = 2});
    unsigned char *lit = caustics_render(world, "caustics_lit.png");

    /* The floor under plain water is lit evenly; with caustics its brightness varies clearly,
     * around about the same mean */
    caustics_stats_t a = caustics_stats(plain, CAUSTICS_LIT_FIRST, CAUSTICS_LIT_LAST);
    caustics_stats_t b = caustics_stats(lit, CAUSTICS_LIT_FIRST, CAUSTICS_LIT_LAST);
    printf("plain mean %f spread %f, caustics mean %f spread %f\n",
        a.mean, a.spread, b.mean, b.spread);
    test_assert(a.mean > 60);
    test_assert(b.spread > a.spread * 3 + 12);
    test_assert(fabsf(b.mean - a.mean) < a.mean * 0.25f);

    stbi_image_free(plain);
    stbi_image_free(lit);
    ecs_fini(world);
}

void WaterCaustics_none_in_shadow(void) {
    ecs_world_t *world = caustics_world(0.5f, true);
    caustics_plane(world);
    unsigned char *plain = caustics_render(world, "caustics_shadow_plain.png");
    ecs_fini(world);

    world = caustics_world(0.5f, true);
    ecs_entity_t plane = caustics_plane(world);
    ecs_set(world, plane, WaterCaustics, {.strength = 1, .scale = 2, .speed = 0.5f,
        .depth = 2});
    unsigned char *lit = caustics_render(world, "caustics_shadow.png");

    /* The board shades the right part of the floor: darker than the left */
    caustics_stats_t sun = caustics_stats(plain, CAUSTICS_LIT_FIRST, CAUSTICS_LIT_LAST);
    caustics_stats_t shade = caustics_stats(plain, CAUSTICS_SHADOW_FIRST,
        CAUSTICS_SHADOW_LAST);
    printf("sunlit mean %f, shaded mean %f\n", sun.mean, shade.mean);
    test_assert(shade.mean < sun.mean * 0.6f);

    /* The sunlit part shows the caustics, the shaded part none */
    caustics_stats_t lit_sun = caustics_stats(lit, CAUSTICS_LIT_FIRST, CAUSTICS_LIT_LAST);
    caustics_stats_t lit_shade = caustics_stats(lit, CAUSTICS_SHADOW_FIRST,
        CAUSTICS_SHADOW_LAST);
    printf("caustics sunlit spread %f, shaded spread %f (plain %f), shaded mean %f\n",
        lit_sun.spread, lit_shade.spread, shade.spread, lit_shade.mean);
    test_assert(lit_sun.spread > sun.spread * 3 + 12);
    test_assert(lit_shade.spread < shade.spread + 2);
    test_assert(fabsf(lit_shade.mean - shade.mean) < 2);

    stbi_image_free(plain);
    stbi_image_free(lit);
    ecs_fini(world);
}

void WaterCaustics_strength_zero_unchanged(void) {
    ecs_world_t *world = caustics_world(0.5f, false);
    caustics_plane(world);
    unsigned char *plain = caustics_render(world, "caustics_zero_plain.png");
    ecs_fini(world);

    /* A strength of 0 renders exactly as no WaterCaustics */
    world = caustics_world(0.5f, false);
    ecs_entity_t plane = caustics_plane(world);
    ecs_set(world, plane, WaterCaustics, {.strength = 0, .scale = 2, .speed = 0.5f,
        .depth = 2});
    ecs_set(world, plane, WaterFlow, {{1, 0}});
    unsigned char *zero = caustics_render(world, "caustics_zero.png");
    test_int(memcmp(plain, zero, CAUSTICS_SIZE * CAUSTICS_SIZE * 4), 0);

    stbi_image_free(plain);
    stbi_image_free(zero);
    ecs_fini(world);
}

void WaterCaustics_deep_floor_unchanged(void) {
    ecs_world_t *world = caustics_world(3, false);
    caustics_plane(world);
    unsigned char *plain = caustics_render(world, "caustics_deep_plain.png");
    ecs_fini(world);

    /* A floor deeper than the depth of the caustics shows none */
    world = caustics_world(3, false);
    ecs_entity_t plane = caustics_plane(world);
    ecs_set(world, plane, WaterCaustics, {.strength = 1, .scale = 2, .speed = 0.5f,
        .depth = 2});
    unsigned char *deep = caustics_render(world, "caustics_deep.png");
    int32_t d = caustics_difference(plain, deep);
    caustics_stats_t s = caustics_stats(deep, CAUSTICS_LIT_FIRST, CAUSTICS_LIT_LAST);
    printf("deep difference %d, spread %f\n", d, s.spread);
    test_assert(d <= 1);

    stbi_image_free(plain);
    stbi_image_free(deep);
    ecs_fini(world);
}

void WaterCaustics_move_over_time(void) {
    ecs_world_t *world = caustics_world(0.5f, false);
    ecs_entity_t plane = caustics_plane(world);
    ecs_set(world, plane, WaterCaustics, {.strength = 1, .scale = 2, .speed = 0.5f,
        .depth = 2});
    unsigned char *a = caustics_render(world, "caustics_time_a.png");

    /* Half a second later the pattern changed */
    int32_t i;
    for (i = 0; i < 30; i ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
    }

    unsigned char *b = caustics_render(world, "caustics_time_b.png");
    int32_t d = caustics_difference(a, b);
    printf("difference after half a second %d\n", d);
    test_assert(d > 20);

    stbi_image_free(a);
    stbi_image_free(b);
    ecs_fini(world);
}

/** Render the floor under water with caustics in a room without openings, lit by a white lamp.
 *
 * @param file Name of the PNG
 * @param y Height of the lamp, whose depth in the water is that of the floor when below 0
 * @param strength Strength of the caustics
 * @param color Color of the floor
 * @return The pixels, freed with stbi_image_free
 */
static unsigned char* caustics_room_render(
    const char *file,
    float y,
    float strength,
    Rgb color)
{
    ecs_world_t *world = caustics_world(1, false);
    ecs_entity_t plane = caustics_plane(world);
    ecs_set(world, plane, WaterCaustics, {.strength = strength, .scale = 2, .speed = 0.5f,
        .depth = 4});
    test_int(ecs_script_run(world, "room",
        "using box.portal\n"
        "using box.transform\n"
        "using box.light\n"
        "using box.view\n"
        "room {\n"
        "  Position: {0, -3, 0}\n"
        "  Sector\n"
        "  AreaVolume: {shape: [{-20, -20}, {20, -20}, {20, 20}, {-20, 20}], height: 20}\n"
        "  AmbientLight: {sky: {255, 255, 255}, ground: {255, 255, 255}, intensity: 0.05}\n"
        "}\n", NULL), 0);
    ecs_entity_t lamp = ecs_new(world);
    ecs_set(world, lamp, Position, {-4, y, 0});
    ecs_set(world, lamp, PointLight, {.intensity = 30, .range = 30});

    ecs_entity_t room = ecs_lookup(world, "room");
    ecs_iter_t it = ecs_each(world, Box);
    test_assert(ecs_each_next(&it));
    ecs_entity_t floor = it.entities[0];
    ecs_iter_fini(&it);
    ecs_set_ptr(world, floor, Rgb, &color);
    ecs_add_pair(world, floor, InSector, room);
    ecs_add_pair(world, plane, InSector, room);
    ecs_add_pair(world, lamp, InSector, room);

    unsigned char *px = caustics_render(world, file);
    ecs_fini(world);

    return px;
}

/** Get the brightness of a gray floor under water with caustics in a room (caustics_room_render).
 *
 * @param file Name of the PNG
 * @param y Height of the lamp
 * @param strength Strength of the caustics
 * @return The brightness of the floor
 */
static caustics_stats_t caustics_room(
    const char *file,
    float y,
    float strength)
{
    unsigned char *px = caustics_room_render(file, y, strength, (Rgb){150, 150, 150});
    caustics_stats_t result = caustics_stats(px, CAUSTICS_LIT_LAST, CAUSTICS_SHADOW_FIRST);
    printf("%s: mean %f spread %f\n", file, result.mean, result.spread);
    stbi_image_free(px);

    return result;
}

void WaterCaustics_lamps_in_a_room(void) {
    caustics_stats_t plain = caustics_room("caustics_room_plain.png", 5, 0);
    caustics_stats_t lit = caustics_room("caustics_room_lit.png", 5, 3);
    test_assert(plain.mean > 60);
    test_assert(lit.spread > plain.spread * 2);

    /* A lamp in the water makes none at its surface */
    plain = caustics_room("caustics_room_under_plain.png", -0.3f, 0);
    lit = caustics_room("caustics_room_under.png", -0.3f, 3);
    test_assert(plain.mean > 60);
    test_assert(fabsf(lit.spread - plain.spread) < 2);
}
/** Render the floor, 8 units under the eye, through caustics under a sun straight above.
 *
 * @param file Name of the PNG
 * @param y Height of the water over the eye, below 0 for an eye above the water
 * @param strength Strength of the caustics
 * @param dry Whether the floor is in a room under the water, open to it
 * @return The pixels, freed with stbi_image_free
 */
static unsigned char* caustics_dive(
    const char *file,
    float y,
    float strength,
    bool dry)
{
    ecs_world_t *world = caustics_world(8, false);
    ecs_entity_t mode = ecs_new(world);
    ecs_set(world, mode, MeshShader, {.water = true, .double_sided = true});
    ecs_iter_t it = ecs_each(world, Camera);
    test_assert(ecs_each_next(&it));
    ecs_entity_t camera = it.entities[0];
    ecs_iter_fini(&it);
    ecs_set(world, camera, Position, {0, 0, 0});
    it = ecs_each(world, DirectionalLight);
    test_assert(ecs_each_next(&it));
    ecs_entity_t sun = it.entities[0];
    ecs_iter_fini(&it);
    ecs_set(world, sun, Rotation, {GLM_PI_2f, 0, 0});

    ecs_entity_t plane = caustics_plane(world);
    ecs_set(world, plane, Position, {0, y, 0});
    ecs_set(world, plane, BackFaceMode, {BackFacePlain});
    ecs_set(world, plane, WaterFlow, {.velocity = {3, 2}});
    ecs_set(world, plane, WaterCaustics, {.strength = strength, .scale = 2, .speed = 0.5f,
        .depth = 30});

    if (dry) {
        test_int(ecs_script_run(world, "room",
            "using box.portal\n"
            "using box.transform\n"
            "using box.light\n"
            "using box.view\n"
            "room {\n"
            "  Position: {0, -9, 0}\n"
            "  Sector\n"
            "  AreaVolume: {shape: [{-20, -20}, {20, -20}, {20, 20}, {-20, 20}], height: 2}\n"
            "}\n"
            "opening {\n"
            "  Position: {0, -7, 0}\n"
            "  Portal\n"
            "  AreaRect: {size: {40, 40}, normal: {0, 1, 0}}\n"
            "}\n", NULL), 0);
        it = ecs_each(world, Box);
        test_assert(ecs_each_next(&it));
        ecs_entity_t floor = it.entities[0];
        ecs_iter_fini(&it);
        ecs_add_pair(world, floor, InSector, ecs_lookup(world, "room"));
        it = ecs_each(world, View);
        test_assert(ecs_each_next(&it));
        View *view = ecs_get_mut(world, it.entities[0], View);
        ecs_iter_fini(&it);
        view->culling = (CullSettings){.enabled = true, .portals = true};
    }

    unsigned char *px = caustics_render(world, file);
    ecs_fini(world);

    return px;
}

/** Get the correlation of the green of two captures, 1 for the same pattern.
 *
 * @param a The first capture
 * @param b The second capture
 * @return The correlation, 0 for a capture of one color
 */
static float caustics_correlation(
    const unsigned char *a,
    const unsigned char *b)
{
    double sa = 0, sb = 0, aa = 0, bb = 0, ab = 0;
    int32_t i, n = CAUSTICS_SIZE * CAUSTICS_SIZE;
    for (i = 0; i < n; i ++) {
        double p = a[i * 4 + 1], q = b[i * 4 + 1];
        sa += p;
        sb += q;
        aa += p * p;
        bb += q * q;
        ab += p * q;
    }

    double scale = (aa - sa * sa / n) * (bb - sb * sb / n);

    return scale > 1 ? (float)((ab - sa * sb / n) / sqrt(scale)) : 0.0f;
}

void WaterCaustics_same_from_below(void) {
    unsigned char *above = caustics_dive("caustics_dive_above.png", -0.3f, 3, false);
    unsigned char *below = caustics_dive("caustics_dive_below.png", 0.3f, 3, false);
    caustics_stats_t from_above = caustics_stats(above, 0, CAUSTICS_SIZE - 1);
    caustics_stats_t from_below = caustics_stats(below, 0, CAUSTICS_SIZE - 1);
    float same = caustics_correlation(above, below);
    printf("spread above %f below %f correlation %f\n", from_above.spread, from_below.spread, same);
    test_assert(from_above.spread > 20);
    test_assert(from_below.spread > from_above.spread * 0.7f);
    test_assert(same > 0.9f);
    stbi_image_free(above);
    stbi_image_free(below);
}

void WaterCaustics_dry_room_from_below(void) {
    unsigned char *plain = caustics_dive("caustics_dry_plain.png", 0.3f, 0, true);
    unsigned char *lit = caustics_dive("caustics_dry_lit.png", 0.3f, 3, true);
    caustics_stats_t stats = caustics_stats(plain, 0, CAUSTICS_SIZE - 1);
    int32_t d = caustics_difference(plain, lit);
    printf("mean %f difference %d\n", stats.mean, d);
    test_assert(stats.mean > 60);
    test_assert(d <= 1);
    stbi_image_free(plain);
    stbi_image_free(lit);
}
void WaterCaustics_color_of_the_lamp(void) {
    Rgb blue = {30, 40, 120};
    unsigned char *plain = caustics_room_render("caustics_blue_plain.png", 5, 0, blue);
    unsigned char *lit = caustics_room_render("caustics_blue_lit.png", 5, 2, blue);
    int32_t i, c, added[3] = { 0, 0, 0 };
    for (i = 0; i < CAUSTICS_SIZE * CAUSTICS_SIZE; i ++) {
        for (c = 0; c < 3 && lit[i * 4 + 2] > plain[i * 4 + 2]; c ++) {
            added[c] += lit[i * 4 + c] - plain[i * 4 + c];
        }
    }

    // The lines of a white lamp are white on a blue floor, so they add more red than blue to it
    printf("added %d %d %d\n", added[0], added[1], added[2]);
    test_assert(added[2] > CAUSTICS_SIZE * CAUSTICS_SIZE);
    test_assert(added[0] > added[2]);
    stbi_image_free(plain);
    stbi_image_free(lit);
}
