/**
 * @file Water.c
 * @brief Tests for how a Water surface shades over what lies below it, checked on PNG captures.
 *
 * The cases look straight down from a camera 10 units above the water plane y = 0 into a square
 * capture of WATER_SIZE pixels, with a 60 degree field of view: +x runs to the right of the
 * image, the row of z = 0 is the middle one. Most cases have a gray slope below the water that
 * rises along +x as y = -1 + x / 4, so the water is shallow toward the shore at x = 4 and deep
 * toward -x; past the shore the slope is above the water and hides it.
 *
 * The scene is lit by a white ambient only; a point light of intensity 0 out of reach replaces
 * the default sun.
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

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#include <stb_image_write.h>

/** Edge of the square captures */
#define WATER_SIZE (64)

/** Height of the camera above the water */
#define WATER_EYE (10.0f)

/** Create a headless world that renders on the main thread, with every lighting feature of
 * Scene and a MeshShader for water, a white ambient and no sun.
 *
 * @param clear Clear color of the view, display encoded
 * @return The world
 */
static ecs_world_t* water_world(
    rgba clear)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_singleton_set(world, Scene, {.baked = true, .reflections = true, .punctual_shadows = true,
        .cookies = true, .environment = true, .aerial_perspective = true});
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_set(world, ecs_new(world), MeshShader, {.water = true});
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_singleton_set(world, AmbientLight, {.sky = {255, 255, 255},
        .ground = {255, 255, 255}, .intensity = 1});
    ecs_entity_t light = ecs_new(world);
    ecs_set(world, light, Position, {1000, 1000, 1000});
    ecs_set(world, light, PointLight, {.intensity = 0, .range = 0.1f});

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, WATER_EYE, 0});
    ecs_set(world, camera, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = clear},
        .lighting = {.enabled = true}});

    return world;
}

/** Add the gray slope y = -1 + x / 4 below the water, a quad turned about z.
 *
 * @param world The world
 * @return The slope
 */
static ecs_entity_t water_slope(
    ecs_world_t *world)
{
    ecs_entity_t parent = ecs_new(world);
    ecs_set(world, parent, Position, {0, -1, 0});
    ecs_set(world, parent, Rotation, {0, 0, atanf(0.25f)});
    ecs_entity_t e = ecs_new_w_pair(world, EcsChildOf, parent);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, e, Quad, {30, 30});
    ecs_set(world, e, Rgb, {128, 128, 128});
    ecs_set(world, e, PbrMaterial, {.metallic = 0, .roughness = 1});

    return e;
}

/** Add a box of black albedo that shows its emission.
 *
 * @param world The world
 * @param x X of its center
 * @param y Y of its center
 * @param size Edge of the box
 * @param r Red of the emission
 * @param g Green of the emission
 * @param b Blue of the emission
 * @return The box
 */
static ecs_entity_t water_glow(
    ecs_world_t *world,
    float x,
    float y,
    float size,
    uint8_t r,
    uint8_t g,
    uint8_t b)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {x, y, 0});
    ecs_set(world, e, Box, {size, size, size});
    ecs_set(world, e, Rgb, {0, 0, 0});
    ecs_set(world, e, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, e, Emissive, {.strength = 1, .color = {r, g, b}});

    return e;
}

/** Get the Water of the cases: no foam, no refraction, a body that hides what is behind it
 * (visibility 0.001), a white absorption, a green shallow and a blue deep color of depth 3.
 *
 * @return The Water
 */
static Water water_default(void)
{
    return (Water){
        .shallow_color = {0, 255, 0},
        .deep_color = {0, 0, 255},
        .depth = 3,
        .visibility = 0.001f,
        .absorption = {255, 255, 255},
        .refraction = 0,
        .foam_color = {255, 255, 255},
        .foam_width = 0,
        .foam_texture = 0,
        .foam_scale = 1,
        .ripple_scale = 0,
        .ripple_velocity = {0, 0}
    };
}

/** Add the water plane y = 0, a 12x12 quad facing up that fills the capture.
 *
 * @param world The world
 * @param water Its Water
 * @return The water
 */
static ecs_entity_t water_plane(
    ecs_world_t *world,
    const Water *water)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, e, Quad, {12, 12});
    ecs_set(world, e, Rgb, {255, 0, 255});
    ecs_set(world, e, PbrMaterial, {.metallic = 0, .roughness = 0.3f});
    ecs_set_ptr(world, e, Water, water);

    return e;
}

/** Run frames without new device errors.
 *
 * @param world The world
 * @param count Frames to run
 */
static void water_frames(
    ecs_world_t *world,
    int32_t count)
{
    box_render_gpu_stats_t before, after;
    bool started = box_render_gpu_stats(world, &before);
    int32_t i;
    for (i = 0; i < count; i ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_stats(world, &after), true);
    if (started) {
        test_int(after.count.errors, before.count.errors);
    } else {
        test_int(after.count.errors, 0);
    }
}

/** Write an image into the temporary folder of the world and load it as a texture.
 *
 * @param world The world
 * @param name File name
 * @param px RGBA pixels, size by size
 * @param size Width and height
 * @return The texture, loaded
 */
static ecs_entity_t water_texture(
    ecs_world_t *world,
    const char *name,
    const uint8_t *px,
    int32_t size)
{
    char *file = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir, name);
    test_assert(stbi_write_png(file, size, size, 4, px, size * 4) != 0);
    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    int32_t frames = 0;
    while (ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
        frames ++;
    }

    test_int(ecs_get(world, tex, TextureStatus)->state, LoadReady);
    ecs_os_free(file);

    return tex;
}

/** Create a normal map of one tilt toward +U everywhere: (0.5, 0, 0.866) in tangent space.
 *
 * @param world The world
 * @return The texture
 */
static ecs_entity_t water_tilt(
    ecs_world_t *world)
{
    uint8_t px[8 * 8 * 4];
    int32_t i;
    for (i = 0; i < 8 * 8; i ++) {
        px[i * 4 + 0] = 191;
        px[i * 4 + 1] = 128;
        px[i * 4 + 2] = 238;
        px[i * 4 + 3] = 255;
    }

    return water_texture(world, "water_tilt.png", px, 8);
}

/** Render frames into a capture and load it.
 *
 * @param world The world
 * @param file Name of the PNG
 * @return The pixels, RGBA, freed with stbi_image_free
 */
static unsigned char* water_render(
    ecs_world_t *world,
    const char *file)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = WATER_SIZE, .height = WATER_SIZE,
        .write_to_file = ECS_CONST_CAST(char*, file), .resolution_scale = 1});
    water_frames(world, 4);

    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir, file);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, WATER_SIZE);
    test_int(h, WATER_SIZE);
    ecs_os_free(path);

    return px;
}

/** Get the column of the middle row a point of the plane z = 0 projects to.
 *
 * @param x X of the point
 * @param y Y of the point
 * @return The column
 */
static int32_t water_col(
    float x,
    float y)
{
    float half = (WATER_EYE - y) * tanf(GLM_PIf / 6.0f);

    return (int32_t)floorf((x / half * 0.5f + 0.5f) * (float)WATER_SIZE);
}

/** Get a pixel of the middle row of a capture.
 *
 * @param px The pixels
 * @param col Column
 * @return The pixel, RGBA
 */
static const unsigned char* water_px(
    const unsigned char *px,
    int32_t col)
{
    test_assert(col >= 0 && col < WATER_SIZE);

    return &px[((WATER_SIZE / 2) * WATER_SIZE + col) * 4];
}

void Water_shallow_closer_to_shallow_color(void) {
    ecs_world_t *world = water_world((rgba){0, 0, 0, 255});
    water_slope(world);
    Water w = water_default();
    water_plane(world, &w);
    unsigned char *px = water_render(world, "water_shallow.png");

    // x = 3.5 is 0.125 deep, x = -5 is 2.25 deep
    const unsigned char *shallow = water_px(px, water_col(3.5f, 0));
    const unsigned char *deep = water_px(px, water_col(-5, 0));
    printf("shallow %d %d %d, deep %d %d %d\n", shallow[0], shallow[1], shallow[2],
        deep[0], deep[1], deep[2]);
    test_assert(shallow[1] > shallow[2] + 40);
    test_assert(deep[2] > deep[1] + 40);
    test_assert(shallow[1] > deep[1]);
    test_assert(deep[2] > shallow[2]);

    stbi_image_free(px);
    ecs_fini(world);
}

void Water_object_fades_with_depth(void) {
    ecs_world_t *world = water_world((rgba){0, 0, 0, 255});
    water_slope(world);

    // Red glowing boxes on the slope: the top of the first 0.05 below the water, of the
    // second 1.6
    water_glow(world, 2.6f, -0.35f, 0.6f, 255, 0, 0);
    water_glow(world, -3.6f, -1.9f, 0.6f, 255, 0, 0);
    Water w = water_default();
    w.shallow_color = (Rgb){10, 30, 40};
    w.deep_color = (Rgb){10, 30, 40};
    w.visibility = 2;
    water_plane(world, &w);
    unsigned char *px = water_render(world, "water_fades.png");

    const unsigned char *near_ = water_px(px, water_col(2.6f, -0.05f));
    const unsigned char *far_ = water_px(px, water_col(-3.6f, -1.6f));
    const unsigned char *none = water_px(px, water_col(0, 0));
    printf("near %d %d %d, far %d %d %d, none %d %d %d\n", near_[0], near_[1], near_[2],
        far_[0], far_[1], far_[2], none[0], none[1], none[2]);
    test_assert(near_[0] > 150);
    test_assert(near_[0] > far_[0] + 60);
    test_assert(near_[0] > none[0] + 100);

    stbi_image_free(px);
    ecs_fini(world);
}

/** Render the slope made white under clear water of a black body and an absorption.
 *
 * @param absorption Water.absorption
 * @param file Name of the PNG
 * @return The pixels, RGBA, freed with stbi_image_free
 */
static unsigned char* water_absorption_render(
    Rgb absorption,
    const char *file)
{
    ecs_world_t *world = water_world((rgba){0, 0, 0, 255});
    ecs_entity_t slope = water_slope(world);
    ecs_set(world, slope, Rgb, {255, 255, 255});
    Water w = water_default();
    w.shallow_color = (Rgb){0, 0, 0};
    w.deep_color = (Rgb){0, 0, 0};
    w.visibility = 8;
    w.absorption = absorption;
    ecs_entity_t plane = water_plane(world, &w);

    // Smooth water, so the blur of the snapshot does not mix the depths
    ecs_set(world, plane, PbrMaterial, {.metallic = 0, .roughness = 0.05f});
    unsigned char *px = water_render(world, file);
    unsigned char *copy = ecs_os_malloc(WATER_SIZE * WATER_SIZE * 4);
    memcpy(copy, px, WATER_SIZE * WATER_SIZE * 4);
    stbi_image_free(px);
    ecs_fini(world);

    return copy;
}

void Water_absorption_tints_with_depth(void) {
    // A blue absorption turns the white floor blue, more where the water is deeper
    unsigned char *px = water_absorption_render((Rgb){40, 120, 255}, "water_absorption.png");

    // x = 3.5 is 0.125 deep, x = -5 is 2.25 deep
    const unsigned char *shallow = water_px(px, water_col(3.5f, 0));
    const unsigned char *deep = water_px(px, water_col(-5, 0));
    printf("absorbed shallow %d %d %d, deep %d %d %d\n", shallow[0], shallow[1], shallow[2],
        deep[0], deep[1], deep[2]);
    test_assert(shallow[2] > 60);
    test_assert(deep[2] > 30);
    test_assert(deep[2] > deep[1]);
    test_assert(deep[1] > deep[0]);
    test_assert(deep[2] > deep[0] + 25);

    // The tint grows with the depth: the blue leads the red more relative to the brightness
    float shallow_ratio = (float)shallow[0] / (float)(shallow[2] > 0 ? shallow[2] : 1);
    float deep_ratio = (float)deep[0] / (float)(deep[2] > 0 ? deep[2] : 1);
    printf("red over blue shallow %f, deep %f\n", shallow_ratio, deep_ratio);
    test_assert(shallow_ratio > 0.85f);
    test_assert(deep_ratio < shallow_ratio - 0.2f);

    ecs_os_free(px);
}

void Water_absorption_white_keeps_colors(void) {
    // A white absorption keeps the white floor gray at every depth
    unsigned char *px = water_absorption_render((Rgb){255, 255, 255},
        "water_absorption_white.png");
    int32_t cols[] = {water_col(3.5f, 0), water_col(0, 0), water_col(-5, 0)};
    int32_t i;
    for (i = 0; i < 3; i ++) {
        const unsigned char *p = water_px(px, cols[i]);
        printf("white absorption %d: %d %d %d\n", cols[i], p[0], p[1], p[2]);
        test_assert(abs(p[0] - p[2]) <= 3);
        test_assert(abs(p[1] - p[2]) <= 3);
    }

    test_assert(water_px(px, cols[0])[0] > water_px(px, cols[2])[0]);

    ecs_os_free(px);
}

void Water_foam_at_shore(void) {
    ecs_world_t *world = water_world((rgba){0, 0, 0, 255});
    water_slope(world);
    Water w = water_default();
    w.shallow_color = (Rgb){0, 0, 80};
    w.deep_color = (Rgb){0, 0, 80};
    w.foam_width = 0.5f;
    ecs_entity_t e = water_plane(world, &w);
    unsigned char *px = water_render(world, "water_foam.png");

    // x = 3.5 is 0.125 deep, 0.75 of the foam band; x = 0 is 1 deep, past it
    const unsigned char *shore = water_px(px, water_col(3.5f, 0));
    const unsigned char *open = water_px(px, water_col(0, 0));
    printf("foam %d %d %d, open %d %d %d\n", shore[0], shore[1], shore[2],
        open[0], open[1], open[2]);
    test_assert(shore[0] > 120);
    test_assert(shore[1] > 120);
    test_assert(open[0] < 40);
    stbi_image_free(px);

    // A foam width of 0 has no foam
    w.foam_width = 0;
    ecs_set_ptr(world, e, Water, &w);
    px = water_render(world, "water_no_foam.png");
    shore = water_px(px, water_col(3.5f, 0));
    printf("no foam %d %d %d\n", shore[0], shore[1], shore[2]);
    test_assert(shore[0] < 40);
    test_assert(shore[1] < 40);

    stbi_image_free(px);
    ecs_fini(world);
}

void Water_foam_texture_breaks_up(void) {
    ecs_world_t *world = water_world((rgba){0, 0, 0, 255});
    water_slope(world);

    // A black foam texture cuts the whole band: no foam
    uint8_t black[8 * 8 * 4];
    int32_t i;
    for (i = 0; i < 8 * 8; i ++) {
        black[i * 4 + 0] = black[i * 4 + 1] = black[i * 4 + 2] = 0;
        black[i * 4 + 3] = 255;
    }

    Water w = water_default();
    w.shallow_color = (Rgb){0, 0, 80};
    w.deep_color = (Rgb){0, 0, 80};
    w.foam_width = 0.5f;
    w.foam_texture = water_texture(world, "water_foam_black.png", black, 8);
    water_plane(world, &w);
    unsigned char *px = water_render(world, "water_foam_texture.png");
    const unsigned char *shore = water_px(px, water_col(3.5f, 0));
    printf("textured foam %d %d %d\n", shore[0], shore[1], shore[2]);
    test_assert(shore[0] < 60);

    stbi_image_free(px);
    ecs_fini(world);
}

void Water_sky_counts_as_deep(void) {
    // Nothing below the water: the red clear color must not show, the body is deep
    ecs_world_t *world = water_world((rgba){255, 0, 0, 255});
    Water w = water_default();
    w.visibility = 2;
    w.foam_width = 0.5f;
    water_plane(world, &w);
    unsigned char *px = water_render(world, "water_sky.png");

    const unsigned char *p = water_px(px, WATER_SIZE / 2);
    printf("sky %d %d %d\n", p[0], p[1], p[2]);
    test_assert(p[0] < 40);
    test_assert(p[2] > p[1] + 40);
    test_assert(p[2] > 80);

    stbi_image_free(px);
    ecs_fini(world);
}

void Water_above_not_leaked(void) {
    ecs_world_t *world = water_world((rgba){0, 0, 0, 255});

    // A black floor 3 below clear water, a red box above the water and a green one below it
    ecs_entity_t floor = ecs_new(world);
    ecs_set(world, floor, Position, {0, -3, 0});
    ecs_set(world, floor, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, floor, Quad, {30, 30});
    ecs_set(world, floor, Rgb, {0, 0, 0});
    ecs_set(world, floor, PbrMaterial, {.metallic = 1, .roughness = 1});
    water_glow(world, 2, 1, 1, 255, 0, 0);
    water_glow(world, -2, -2.5f, 1, 0, 255, 0);

    Water w = water_default();
    w.shallow_color = (Rgb){0, 0, 0};
    w.deep_color = (Rgb){0, 0, 0};
    w.visibility = 1000;
    w.refraction = 0.3f;
    ecs_entity_t e = water_plane(world, &w);
    ecs_set(world, e, PbrTextures, {.normal = water_tilt(world)});

    // Smooth water, so the blur of the snapshot does not spread the boxes
    ecs_set(world, e, PbrMaterial, {.metallic = 0, .roughness = 0.05f});
    unsigned char *px = water_render(world, "water_leak.png");

    // The normal map moves the screen point by about 10 pixels along x: the water next to the
    // green box shows it moved, the water next to the red box above does not show it
    int32_t red_left = water_col(1.5f, 0.5f), red_right = water_col(2.5f, 0.5f);
    int32_t green_left = water_col(-2.5f, -2), green_right = water_col(-1.5f, -2);
    int32_t col, green = 0;
    for (col = green_left - 8; col < green_left; col ++) {
        int32_t g = water_px(px, col)[1];
        green = g > green ? g : green;
    }

    for (col = green_right + 1; col < green_right + 8; col ++) {
        int32_t g = water_px(px, col)[1];
        green = g > green ? g : green;
    }

    printf("refracted green %d\n", green);
    test_assert(green > 60);
    for (col = red_left - 9; col < red_left - 1; col ++) {
        printf("left of red %d: %d %d %d\n", col, water_px(px, col)[0], water_px(px, col)[1],
            water_px(px, col)[2]);
        test_assert(water_px(px, col)[0] < 60);
    }

    for (col = red_right + 2; col < red_right + 10 && col < WATER_SIZE; col ++) {
        printf("right of red %d: %d %d %d\n", col, water_px(px, col)[0], water_px(px, col)[1],
            water_px(px, col)[2]);
        test_assert(water_px(px, col)[0] < 60);
    }

    stbi_image_free(px);
    ecs_fini(world);
}

/** Render half transparent red glass 2 above blue water, which hides what was drawn before it.
 *
 * @param origin Height of the origin of the water, whose surface is at y = 0 for every origin
 * @param file Name of the PNG
 * @param out Receives the pixel in the middle of the glass, RGBA
 */
static void water_glass(
    float origin,
    const char *file,
    unsigned char *out)
{
    ecs_world_t *world = water_world((rgba){0, 0, 0, 255});
    ecs_set(world, ecs_new(world), MeshShader, {.blend = AlphaBlend});

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, origin, 0});
    Mesh3 *m = ecs_ensure(world, e, Mesh3);
    const vec3 vertices[4] = {
        { -6, -origin, -6 }, { 6, -origin, -6 }, { 6, -origin, 6 }, { -6, -origin, 6 }
    };
    const uint32_t indices[6] = { 3, 1, 0, 1, 3, 2 };
    ecs_vec_init_t(NULL, &m->vertices, vec3, 4);
    ecs_vec_set_count_t(NULL, &m->vertices, vec3, 4);
    ecs_os_memcpy_n(ecs_vec_first(&m->vertices), vertices, vec3, 4);
    ecs_vec_init_t(NULL, &m->indices, uint32_t, 6);
    ecs_vec_set_count_t(NULL, &m->indices, uint32_t, 6);
    ecs_os_memcpy_n(ecs_vec_first(&m->indices), indices, uint32_t, 6);
    ecs_modified(world, e, Mesh3);
    ecs_set(world, e, PbrMaterial, {.metallic = 0, .roughness = 0.3f});
    Water w = water_default();
    ecs_set_ptr(world, e, Water, &w);

    ecs_entity_t glass = ecs_new(world);
    ecs_set(world, glass, Position, {0, 2, 0});
    ecs_set(world, glass, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, glass, Quad, {4, 4});
    ecs_set(world, glass, Rgb, {255, 0, 0});
    ecs_set(world, glass, Opacity, {0.5f});

    unsigned char *px = water_render(world, file);
    ecs_os_memcpy_n(out, water_px(px, WATER_SIZE / 2), unsigned char, 4);
    printf("water origin %g: glass %d %d %d\n", (double)origin, out[0], out[1], out[2]);
    stbi_image_free(px);
    ecs_fini(world);
}

void Water_glass_in_front_draws_over(void) {
    // An origin at the surface, and one behind the camera, nearer than the glass
    unsigned char at_surface[4], behind_eye[4];
    water_glass(0, "water_glass_near.png", at_surface);
    water_glass(2 * WATER_EYE, "water_glass_behind.png", behind_eye);

    test_assert(at_surface[0] > 100);
    test_assert(at_surface[2] > 60);
    int32_t c;
    for (c = 0; c < 3; c ++) {
        test_assert(abs((int32_t)at_surface[c] - (int32_t)behind_eye[c]) <= 2);
    }
}

/** Blue of the middle column of the last water_dive, from the top */
static unsigned char water_dive_column[WATER_SIZE];

/** Render a body of blue green water with a visibility of 4 from an eye above or under its surface
 * y = 0, under a sun straight above and a white ambient, with a red glow 3 above the surface.
 *
 * @param file Name of the PNG
 * @param y Height of the eye
 * @param pitch Pitch of the eye, straight down or straight up
 * @param mode Whether the back faces of the water draw
 * @param rooms Script of the rooms of the scene, NULL for none
 * @param out Receives the pixel in the middle, RGBA
 */
static void water_dive(
    const char *file,
    float y,
    float pitch,
    BackFaceMode mode,
    const char *rooms,
    unsigned char *out)
{
    ecs_world_t *world = water_world((rgba){0, 0, 0, 255});
    ecs_set(world, ecs_new(world), MeshShader, {.water = true, .double_sided = true});
    ecs_iter_t it = ecs_each(world, Camera);
    test_assert(ecs_each_next(&it));
    ecs_entity_t camera = it.entities[0];
    ecs_iter_fini(&it);
    ecs_set(world, camera, Position, {0, y, 0});
    ecs_set(world, camera, Rotation, {pitch, 0, 0});

    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = 1});

    Water w = water_default();
    w.shallow_color = w.deep_color = (Rgb){40, 100, 120};
    w.visibility = 4;
    ecs_entity_t water = water_plane(world, &w);
    ecs_set_id(world, water, ecs_id(BackFaceMode), sizeof(BackFaceMode), &mode);
    if (pitch > 0) {
        water_glow(world, 0, 3, 2, 255, 0, 0);
    }

    if (rooms) {
        test_int(ecs_script_run(world, "rooms", rooms, NULL), 0);
        it = ecs_each(world, View);
        test_assert(ecs_each_next(&it));
        View *view = ecs_get_mut(world, it.entities[0], View);
        ecs_iter_fini(&it);
        view->culling = (CullSettings){.enabled = true, .portals = true};
    }

    unsigned char *px = water_render(world, file);
    ecs_os_memcpy_n(out, water_px(px, WATER_SIZE / 2), unsigned char, 4);
    int32_t row;
    for (row = 0; row < WATER_SIZE; row ++) {
        water_dive_column[row] = px[(row * WATER_SIZE + WATER_SIZE / 2) * 4 + 2];
    }

    printf("%s: %d %d %d\n", file, out[0], out[1], out[2]);
    stbi_image_free(px);
    ecs_fini(world);
}

void Water_same_body_from_below(void) {
    unsigned char above[4], below[4];
    water_dive("water_from_above.png", 5, -GLM_PI_2f, BackFacePlain, NULL, above);
    water_dive("water_from_below.png", -5, -GLM_PI_2f, BackFacePlain, NULL, below);

    // From above the surface adds its reflection of the white ambient, 2% of it
    int32_t c;
    test_assert(below[2] > 60);
    for (c = 0; c < 3; c ++) {
        float added = powf((float)above[c] / 255.0f, 2.2f) - powf((float)below[c] / 255.0f, 2.2f);
        test_assert(added > -0.005f && added < 0.03f);
    }
}

void Water_above_shows_from_below(void) {
    unsigned char shallow[4], deep[4];
    water_dive("water_up_shallow.png", -1, GLM_PI_2f, BackFacePlain, NULL, shallow);
    water_dive("water_up_deep.png", -20, GLM_PI_2f, BackFacePlain, NULL, deep);

    // The glow fades into the body with the water between the eye and the surface
    test_assert(shallow[0] > shallow[2] + 40);
    test_assert(deep[2] > deep[0] + 20);
}

void Water_below_only_in_the_water(void) {
    unsigned char culled[4], room[4];
    water_dive("water_below_culled.png", -5, -GLM_PI_2f, BackFaceCull, NULL, culled);
    water_dive("water_below_room.png", -5, -GLM_PI_2f, BackFacePlain,
        "using box.transform\n"
        "using box.view\n"
        "room {\n"
        "  Position: {0, -7, 0}\n"
        "  Sector\n"
        "  AreaVolume: {shape: [{-2, -2}, {2, -2}, {2, 2}, {-2, 2}], height: 4}\n"
        "}\n", room);

    int32_t c;
    for (c = 0; c < 3; c ++) {
        test_assert(culled[c] <= 2);
        test_assert(room[c] <= 2);
    }
}

void Water_dry_volume_holds_the_eye(void) {
    static const char *hull =
        "using box.transform\n"
        "using box.geometry\n"
        "using box.controllers\n"
        "outline {\n"
        "  Path2D: {start: {-2, -2}, closed: true, segments: [{kind: Line, end: {2, -2}},\n"
        "    {kind: Line, end: {2, 2}}, {kind: Line, end: {-2, 2}}]}\n"
        "}\n"
        "hull { Position: {%d, 0, 0}; DryVolume: {outline: outline, bottom: -6, top: 1} }\n";
    unsigned char inside[4], beside[4];
    char *script = ecs_asprintf(hull, 0);
    water_dive("water_dry_inside.png", -5, -GLM_PI_2f, BackFacePlain, script, inside);
    ecs_os_free(script);
    script = ecs_asprintf(hull, 3);
    water_dive("water_dry_beside.png", -5, -GLM_PI_2f, BackFacePlain, script, beside);
    ecs_os_free(script);

    int32_t c;
    test_assert(beside[2] > 60);
    for (c = 0; c < 3; c ++) {
        test_assert(inside[c] <= 2);
    }
}

void Water_splits_at_the_water_line(void) {
    unsigned char up[4], down[4];
    water_dive("water_line_up.png", 0, 0.3f, BackFacePlain, NULL, up);
    water_dive("water_line_down.png", 0, -0.3f, BackFacePlain, NULL, down);

    // The eye is on the surface: the near plane is above it in the one, under it in the other
    int32_t c;
    test_assert(down[2] > 60);
    for (c = 0; c < 3; c ++) {
        test_assert(up[c] <= 2);
    }

    // From the top: nothing, the bright rim, the dark band of the line, the body
    int32_t y, rim = -1, band = -1, dark = 0;
    water_dive("water_line_level.png", 0, 0, BackFacePlain, NULL, up);
    for (y = 0; y < WATER_SIZE; y ++) {
        int32_t blue = water_dive_column[y];
        if (blue > 60 && rim < 0) {
            rim = y;
        }

        if (rim >= 0 && blue < 60) {
            band = band < 0 ? y : band;
            dark ++;
        }
    }

    printf("rim %d, band %d of %d rows\n", rim, band, dark);
    test_assert(rim > WATER_SIZE / 4 && rim < WATER_SIZE / 2);
    test_assert(band > rim);
    test_assert(dark > 0 && dark * 10 < WATER_SIZE);
}

void Water_covers_rooms_from_below(void) {
    // A room above the water on either side, seen where the surface mirrors the body
    static const char *rooms =
        "using box.portal\n"
        "using box.geometry\n"
        "using box.material\n"
        "using box.transform\n"
        "using box.view\n"
        "for i in 0..2 {\n"
        "  \"room_{i}\" {\n"
        "    Position: {0, 0, i * 10 - 5}\n"
        "    Sector\n"
        "    AreaVolume: {shape: [{-2, -1}, {2, -1}, {2, 1}, {-2, 1}], height: 3}\n"
        "  }\n"
        "  \"window_{i}\" {\n"
        "    Position: {0, 1, i * 8 - 4}\n"
        "    Portal\n"
        "    AreaRect: {size: {1.6, 1.6}, normal: {0, 0, 1}}\n"
        "  }\n"
        "  \"glow_{i}\" {\n"
        "    Position: {0, 1.4, i * 10 - 5}; Box: {3, 2.6, 0.4}; Rgb: {0, 0, 0}\n"
        "    Emissive: {strength: 1, color: {255, 0, 0}}\n"
        "    (InSector, \"room_{i}\")\n"
        "  }\n"
        "}\n";
    unsigned char lit[4], px[4];
    water_dive("water_rooms_culled.png", -1, 0.464f, BackFaceCull, rooms, lit);
    water_dive("water_rooms_below.png", -1, 0.464f, BackFacePlain, rooms, px);

    int32_t c;
    test_assert(lit[0] > 200);
    test_assert(px[2] > 60);
    for (c = 0; c < 3; c ++) {
        test_assert(abs((int32_t)px[c] - (int32_t)(int32_t[]){40, 100, 120}[c]) <= 6);
    }
}

void Water_covers_panes_from_below(void) {
    // Over the water a room with a glowing pane in its near opening, and one out on its far side
    static const char *rooms =
        "using box.portal\n"
        "using box.geometry\n"
        "using box.material\n"
        "using box.transform\n"
        "using box.view\n"
        "far {\n"
        "  Position: {0, 3.4, -10}\n"
        "  Sector\n"
        "  AreaVolume: {shape: [{-2, -2}, {2, -2}, {2, 2}, {-2, 2}], height: 6}\n"
        "}\n"
        "for i in 0..2 {\n"
        "  \"window_{i}\" {\n"
        "    Position: {0, 7.2 - i * 2.8, i * 4 - 12}\n"
        "    Portal\n"
        "    AreaRect: {size: {3, 1.8}, normal: {0, 0, 1}}\n"
        "  }\n"
        "}\n"
        "blended { MeshShader: {blend: AlphaBlend} }\n"
        "pane {\n"
        "  Position: {0, 4.4, -8}; Box: {3, 1.8, 0.02}; Rgb: {0, 0, 0}\n"
        "  Opacity: {0.5}; Emissive: {strength: 1, color: {255, 0, 0}}\n"
        "}\n";
    unsigned char over[4], bare[4], pane[4];
    water_dive("water_pane_over.png", 1, 0.477f, BackFacePlain, rooms, over);
    water_dive("water_pane_none.png", -1, 0.6f, BackFacePlain, NULL, bare);
    water_dive("water_pane_covered.png", -1, 0.6f, BackFacePlain, rooms, pane);

    int32_t c;
    test_assert(over[0] > over[2] + 60 && over[0] < 240);
    test_assert(bare[2] > 60);
    for (c = 0; c < 3; c ++) {
        test_assert(abs((int32_t)pane[c] - (int32_t)bare[c]) <= 6);
    }
}

void Water_shows_through_a_window(void) {
    // A room in the water, y = -2 to 2, with a window half under the surface on either side, and
    // over the water a lit room with an opening, which from under the surface is past its mirror
    static const char *rooms =
        "using box.portal\n"
        "using box.geometry\n"
        "using box.material\n"
        "using box.transform\n"
        "using box.view\n"
        "room {\n"
        "  Position: {0, -2, 0}\n"
        "  Sector\n"
        "  AreaVolume: {shape: [{-2, -2}, {2, -2}, {2, 2}, {-2, 2}], height: 4}\n"
        "}\n"
        "for i in 0..2 {\n"
        "  \"window_{i}\" {\n"
        "    Position: {0, 0, i * 4 - 2}\n"
        "    Portal\n"
        "    AreaRect: {size: {3, 3}, normal: {0, 0, 1}}\n"
        "  }\n"
        "}\n"
        "floor {\n"
        "  Position: {0, -1.9, 0}; Box: {4, 0.1, 4}; Rgb: {0, 0, 0}\n"
        "  Emissive: {strength: 1, color: {255, 0, 0}}\n"
        "  (InSector, room)\n"
        "}\n"
        "far {\n"
        "  Position: {0, 0.2, -10}\n"
        "  Sector\n"
        "  AreaVolume: {shape: [{-2, -2}, {2, -2}, {2, 2}, {-2, 2}], height: 2}\n"
        "}\n"
        "far_window {\n"
        "  Position: {0, 1.2, -8}\n"
        "  Portal\n"
        "  AreaRect: {size: {3, 1.8}, normal: {0, 0, 1}}\n"
        "}\n"
        "far_wall {\n"
        "  Position: {0, 1.2, -11}; Box: {4, 2, 0.1}; Rgb: {0, 0, 0}\n"
        "  Emissive: {strength: 1, color: {255, 0, 0}}\n"
        "  (InSector, far)\n"
        "}\n";
    unsigned char down[4], up[4], air[4], floor[4];
    water_dive("water_window_down.png", 0.5f, -0.4f, BackFacePlain, rooms, down);
    water_dive("water_window_up.png", -1, 0.2f, BackFacePlain, rooms, up);
    water_dive("water_window_air.png", -1, 0.6f, BackFacePlain, rooms, air);
    water_dive("water_window_floor.png", -1, -1.4f, BackFacePlain, rooms, floor);

    int32_t c;
    test_assert(down[2] > 60);
    for (c = 0; c < 3; c ++) {
        int32_t body = (int32_t[]){40, 100, 120}[c];
        test_assert(abs((int32_t)down[c] - body) <= 6);
        test_assert(abs((int32_t)up[c] - body) <= 6);
        test_assert(air[c] <= 2);
    }

    // The room itself is dry, however low it lies
    test_assert(floor[0] > 250 && floor[1] <= 2 && floor[2] <= 2);
}

/** What a room with a door uses, and the door: along the view, 0.2 beside an eye 2 over the water
 * that stands in it on the side of the room, so all it looks at is behind the plane of the door */
#define WATER_DOOR \
    "using box.portal\n" \
    "using box.geometry\n" \
    "using box.material\n" \
    "using box.transform\n" \
    "using box.view\n" \
    "door {\n" \
    "  Position: {0.2, 2, 0}\n" \
    "  Portal\n" \
    "  AreaRect: {size: {1.6, 1.6}, normal: {1, 0, 0}}\n" \
    "}\n"

void Water_shows_from_a_doorway(void) {
    // A room over the water with a window ahead
    static const char *room = WATER_DOOR
        "room {\n"
        "  Position: {0, 0.8, 0}\n"
        "  Sector\n"
        "  AreaVolume: {shape: [{-3, -2}, {0.2, -2}, {0.2, 2}, {-3, 2}], height: 2.4}\n"
        "}\n"
        "window {\n"
        "  Position: {-0.9, 2, -2}\n"
        "  Portal\n"
        "  AreaRect: {size: {2, 2}, normal: {0, 0, 1}}\n"
        "}\n";
    unsigned char bare[4], door[4];
    water_dive("water_door_none.png", 2, -0.35f, BackFacePlain, NULL, bare);
    water_dive("water_door_sea.png", 2, -0.35f, BackFacePlain, room, door);

    int32_t c;
    test_assert(bare[2] > 60);
    for (c = 0; c < 3; c ++) {
        test_assert(abs((int32_t)door[c] - (int32_t)bare[c]) <= 2);
    }
}

void Water_not_in_a_room_from_its_doorway(void) {
    // A room that reaches 3 under the water, with a glowing floor
    static const char *room = WATER_DOOR
        "room {\n"
        "  Position: {0, -3, 0}\n"
        "  Sector\n"
        "  AreaVolume: {shape: [{-3, -2}, {0.2, -2}, {0.2, 2}, {-3, 2}], height: 6}\n"
        "}\n"
        "floor {\n"
        "  Position: {-1.4, -2.9, 0}; Box: {3.2, 0.1, 4}; Rgb: {0, 0, 0}\n"
        "  Emissive: {strength: 1, color: {255, 0, 0}}\n"
        "  (InSector, room)\n"
        "}\n";
    unsigned char floor[4];
    water_dive("water_door_dry.png", 2, -1.3f, BackFacePlain, room, floor);

    test_assert(floor[0] > 250 && floor[1] <= 2 && floor[2] <= 2);
}

/** A room 1 to 9 under the sea, a lamp in it, and over its floor a pool of red brown water whose
 * surface is at y = -5 */
#define WATER_POOL \
    "using box.portal\n" \
    "using box.geometry\n" \
    "using box.light\n" \
    "using box.material\n" \
    "using box.transform\n" \
    "using box.view\n" \
    "room {\n" \
    "  Position: {0, -9, 0}\n" \
    "  Sector\n" \
    "  AreaVolume: {shape: [{-3, -3}, {3, -3}, {3, 3}, {-3, 3}], height: 8}\n" \
    "  AmbientLight: {sky: {255, 255, 255}, ground: {255, 255, 255}, intensity: 0.2}\n" \
    "}\n" \
    "lamp {\n" \
    "  Position: {1, -3, 0}; Rgb: {255, 255, 255}; PointLight: {intensity: 10, range: 8}\n" \
    "  (InSector, room)\n" \
    "}\n" \
    "pool {\n" \
    "  Position: {0, -5, 0}\n" \
    "  Mesh3: {\n" \
    "    vertices: [{-3, 0, -3}, {3, 0, -3}, {3, 0, 3}, {-3, 0, 3}],\n" \
    "    indices: [3, 1, 0, 1, 3, 2]\n" \
    "  }\n" \
    "  PbrMaterial: {metallic: 0, roughness: 0.3}\n" \
    "  BackFaceMode: BackFacePlain\n" \
    "  Water: {\n" \
    "    shallow_color: {160, 70, 30}, deep_color: {160, 70, 30}, visibility: 4,\n" \
    "    refraction: 0, foam_width: 0, ripple_scale: 0\n" \
    "  }\n" \
    "  (InSector, room)\n" \
    "}\n"

/** An opening of the room to the outdoors, over the pool */
#define WATER_POOL_WINDOW \
    "window {\n" \
    "  Position: {0, -3.6, -3}\n" \
    "  Portal\n" \
    "  AreaRect: {size: {3, 2}, normal: {0, 0, 1}}\n" \
    "}\n"

void Water_pool_shows_in_a_room(void) {
    unsigned char shut[4], open[4];
    water_dive("water_pool_shut.png", -2, -0.9f, BackFacePlain, WATER_POOL, shut);
    water_dive("water_pool_open.png", -2, -0.9f, BackFacePlain,
        WATER_POOL WATER_POOL_WINDOW, open);

    int32_t c;
    test_assert(shut[0] > 60 && shut[0] > shut[2] + 30);
    for (c = 0; c < 3; c ++) {
        test_assert(abs((int32_t)open[c] - (int32_t)shut[c]) <= 6);
    }
}

void Water_pool_shows_from_a_hatch(void) {
    // The eye stands in a hatch of the room to the outdoors, right under its ceiling
    unsigned char shut[4], open[4];
    water_dive("water_pool_no_hatch.png", -1.1f, -GLM_PI_2f, BackFacePlain, WATER_POOL, shut);
    water_dive("water_pool_hatch.png", -1.1f, -GLM_PI_2f, BackFacePlain, WATER_POOL
        "hatch {\n"
        "  Position: {0, -1, 0}\n"
        "  Portal\n"
        "  AreaRect: {size: {2, 2}, normal: {0, 1, 0}}\n"
        "}\n", open);

    int32_t c;
    test_assert(shut[0] > 60 && shut[0] > shut[2] + 30);
    for (c = 0; c < 3; c ++) {
        test_assert(abs((int32_t)open[c] - (int32_t)shut[c]) <= 6);
    }
}

void Water_pool_same_body_from_below(void) {
    unsigned char above[4], below[4], cellar[4];
    water_dive("water_pool_above.png", -2, -GLM_PI_2f, BackFacePlain, WATER_POOL, above);
    water_dive("water_pool_below.png", -7, -GLM_PI_2f, BackFacePlain, WATER_POOL, below);

    // The lamp and the ambient of the room light it from both sides, not the sun and the sky
    int32_t c;
    test_assert(below[0] > 60);
    for (c = 0; c < 3; c ++) {
        float added = powf((float)above[c] / 255.0f, 2.2f) - powf((float)below[c] / 255.0f, 2.2f);
        test_assert(added > -0.005f && added < 0.03f);
    }

    // A room under the pool is dry
    water_dive("water_pool_cellar.png", -12, -GLM_PI_2f, BackFacePlain, WATER_POOL
        "cellar {\n"
        "  Position: {0, -14, 0}\n"
        "  Sector\n"
        "  AreaVolume: {shape: [{-3, -3}, {3, -3}, {3, 3}, {-3, 3}], height: 4}\n"
        "}\n", cellar);
    for (c = 0; c < 3; c ++) {
        test_assert(cellar[c] <= 2);
    }
}

void Water_pool_splits_at_the_water_line(void) {
    unsigned char up[4], down[4];
    water_dive("water_pool_line_up.png", -5, 0.3f, BackFacePlain, WATER_POOL, up);
    water_dive("water_pool_line_down.png", -5, -0.3f, BackFacePlain, WATER_POOL, down);

    int32_t c;
    test_assert(down[0] > 60);
    for (c = 0; c < 3; c ++) {
        test_assert(up[c] <= 2);
    }
}

void Water_pool_hides_the_sea(void) {
    // Out of the pool the eye sees the empty room, not the sea over it, nor its fog
    unsigned char sea[4], none[4], bare[4], pane[4];
    water_dive("water_pool_sea.png", -7, 1.4f, BackFacePlain,
        WATER_POOL WATER_POOL_WINDOW, sea);
    water_dive("water_pool_no_sea.png", -7, 1.4f, BackFaceCull,
        WATER_POOL WATER_POOL_WINDOW, none);

    // Past the critical angle the surface mirrors the pool, over a pane in the window too
    water_dive("water_pool_bare.png", -6, 0.45f, BackFacePlain, WATER_POOL, bare);
    water_dive("water_pool_pane.png", -6, 0.45f, BackFacePlain, WATER_POOL WATER_POOL_WINDOW
        "blended { MeshShader: {blend: AlphaBlend} }\n"
        "pane {\n"
        "  Position: {0, -3.6, -3}; Box: {3, 2, 0.02}; Rgb: {0, 0, 0}\n"
        "  Opacity: {0.5}; Emissive: {strength: 1, color: {0, 0, 255}}\n"
        "}\n", pane);

    int32_t c;
    test_assert(none[0] > none[2] + 30);
    test_assert(bare[0] > 60 && bare[0] > bare[2] + 30);
    for (c = 0; c < 3; c ++) {
        test_assert(abs((int32_t)sea[c] - (int32_t)none[c]) <= 2);
        test_assert(abs((int32_t)pane[c] - (int32_t)bare[c]) <= 6);
    }
}

/** A green glow under the pool, at the end of the room the eye looks to */
#define WATER_POOL_GLOW \
    "mirrors { MeshShader: {water: true, double_sided: true, planar_reflection: true} }\n" \
    "glow {\n" \
    "  Position: {0, -7.05, -2.9}; Box: {6, 3.9, 0.1}; Rgb: {0, 0, 0}\n" \
    "  Emissive: {strength: 4, color: {0, 255, 0}}\n" \
    "  (InSector, room)\n" \
    "}\n"

void Water_pool_mirrors_its_bottom(void) {
    unsigned char flat[4], mirrored[4], seen[4];
    const char *mirror = WATER_POOL WATER_POOL_GLOW
        "pool { PlanarReflection: {double_sided: true} }\n";
    water_dive("water_pool_flat.png", -6, 0.6f, BackFacePlain, WATER_POOL WATER_POOL_GLOW, flat);
    water_dive("water_pool_mirrored.png", -6, 0.6f, BackFacePlain, mirror, mirrored);
    water_dive("water_pool_glow.png", -6, -0.6f, BackFacePlain, mirror, seen);

    // Past the critical angle the glow looks as it does straight on, as far away in the water
    int32_t c;
    test_assert(flat[1] < flat[0]);
    test_assert(seen[1] > flat[1] + 60);
    for (c = 0; c < 3; c ++) {
        test_assert(abs((int32_t)mirrored[c] - (int32_t)seen[c]) <= 6);
    }
}

void Water_cutout_opens_water(void) {
    ecs_world_t *world = water_world((rgba){0, 0, 0, 255});

    // With texture_scroll the shader has no inter stage variable left for the cut
    ecs_set(world, ecs_new(world), MeshShader, {.water = true, .texture_scroll = true,
        .alpha_cutout = true});
    water_glow(world, -2, -2, 2, 255, 0, 0);
    water_glow(world, 2, -2, 2, 255, 0, 0);
    Water w = water_default();
    ecs_entity_t sea = water_plane(world, &w);

    // The glow at x = 2, a box like the floor of a boat, takes the water above it away
    ecs_entity_t floor = ecs_new(world);
    ecs_set(world, floor, Position, {2, -4, 0});
    ecs_set(world, floor, Box, {2, 0.1f, 2});
    ecs_set(world, floor, Cutout, {.target = sea, .mode = CutProjected, .axis = CutY,
        .depth = 10});
    unsigned char *px = water_render(world, "water_cutout.png");
    const unsigned char *open = water_px(px, water_col(2, 0));
    const unsigned char *closed = water_px(px, water_col(-2, 0));
    printf("open %d %d %d, closed %d %d %d\n", open[0], open[1], open[2], closed[0], closed[1],
        closed[2]);
    test_assert(open[0] > 150 && open[2] < 60);
    test_assert(closed[0] < 60 && closed[2] > 60);

    stbi_image_free(px);
    ecs_fini(world);
}
