/**
 * @file Layer.c
 * @brief Tests for layered scenes: a scaled layer is a Scene drawn by its own view of a lower
 * order, from a camera that follows the near camera divided by the scale (LayerFollow). The
 * near view does not clear, so it draws over the far layer with a depth of its own, and a
 * DrawRange hands a shape over to its proxy in the far layer by distance.
 *
 * The near camera looks down -z into a 64x64 image. The views are C literals, so they are unlit
 * and have no sky: a red shape shows red, a green one green, the clear is black.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

/** Edge in pixels of the images */
#define LAYER_SIZE (64)

/** Scale of the far layer, 1:1000 */
#define LAYER_SCALE (1000.0)

/** Entities of a layered world */
typedef struct layer_world_t {
    ecs_world_t *world;  /**< The world */
    ecs_entity_t camera; /**< Camera of the near layer */
    ecs_entity_t scene;  /**< Root of the far layer */
} layer_world_t;

/** Create a headless world that renders with the GPU on the main thread, a near camera and a
 * far layer whose camera follows it, both scenes with draw ranges in their mesh shader.
 *
 * The near view has order 1 and does not clear; the far view has order 0 and clears to black.
 *
 * @param x X position of the near camera
 * @return The world and its entities
 */
static layer_world_t layer_world(
    double x)
{
    layer_world_t result = { .world = ecs_init() };
    ecs_world_t *world = result.world;
    ECS_IMPORT(world, Box);

    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_set(world, ecs_new(world), MeshShader, {.draw_range = true});

    result.camera = ecs_new(world);
    ecs_set(world, result.camera, Position, {x, 0, 0});
    ecs_set(world, result.camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_set(world, ecs_new(world), View, {.camera = result.camera, .order = 1,
        .culling = {.enabled = true}});

    result.scene = ecs_new(world);
    ecs_set(world, result.scene, Scene, {0});
    ecs_entity_t shader = ecs_new_w_pair(world, EcsChildOf, result.scene);
    ecs_set(world, shader, MeshShader, {.draw_range = true});

    ecs_entity_t far = ecs_new_w_pair(world, EcsChildOf, result.scene);
    ecs_set(world, far, Camera, {.fov = 90, .near_ = 0.001f, .far_ = 10});
    ecs_set(world, far, LayerFollow, {.source = result.camera, .scale = LAYER_SCALE});
    ecs_set(world, ecs_new(world), View, {.camera = far,
        .culling = {.enabled = true},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});

    return result;
}

/** Create a flat box facing the camera.
 *
 * @param world The world
 * @param parent Its parent, 0 for none
 * @param size Its width and height
 * @param color Its color
 * @return The box
 */
static ecs_entity_t layer_box(
    ecs_world_t *world,
    ecs_entity_t parent,
    float size,
    Rgb color)
{
    ecs_entity_t result = parent ? ecs_new_w_pair(world, EcsChildOf, parent) : ecs_new(world);
    ecs_set(world, result, Box, {size, size, 0.1f});
    ecs_set_ptr(world, result, Rgb, &color);

    return result;
}

/** Render a frame into an image file and load its pixels.
 *
 * @param world The world
 * @param file Image file in the temporary folder
 * @return RGBA pixels, freed with stbi_image_free
 */
static unsigned char* layer_capture(
    ecs_world_t *world,
    const char *file)
{
    ecs_entity_t e = ecs_lookup(world, "capture");
    if (!e) {
        e = ecs_entity(world, { .name = "capture" });
    }

    ecs_set(world, e, Surface, {.width = LAYER_SIZE, .height = LAYER_SIZE,
        .write_to_file = ECS_CONST_CAST(char*, file), .resolution_scale = 1});
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir, file);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, LAYER_SIZE);
    test_int(h, LAYER_SIZE);
    ecs_os_free(path);

    return px;
}

/** Get the color of a pixel: 1 red, 2 green, 0 black, -1 anything else.
 *
 * @param px The pixels
 * @param x Column
 * @param y Row
 * @return The color
 */
static int32_t layer_color(
    const unsigned char *px,
    int32_t x,
    int32_t y)
{
    const unsigned char *p = &px[(y * LAYER_SIZE + x) * 4];
    bool red = p[0] > 200 && p[1] < 30 && p[2] < 30;
    bool green = p[0] < 30 && p[1] > 200 && p[2] < 30;
    bool black = p[0] < 30 && p[1] < 30 && p[2] < 30;

    int32_t result = -1;

    if (red) {
        result = 1;
    } else if (green) {
        result = 2;
    } else if (black) {
        result = 0;
    }

    return result;
}

/** The far wall stands 1 unit in front of the far camera, nearer than the near box is to the
 * near camera, and covers the image; the near box still draws over it. The near camera is away
 * from the origin, so the wall shows only when the far camera follows it.
 */
void Layer_near_draws_over_far(void) {
    layer_world_t l = layer_world(3000);
    ecs_world_t *world = l.world;

    ecs_entity_t near = layer_box(world, 0, 4, (Rgb){255, 0, 0});
    ecs_set(world, near, Position, {3000, 0, -10});
    ecs_entity_t wall = layer_box(world, l.scene, 20, (Rgb){0, 255, 0});
    ecs_set(world, wall, Position, {3, 0, -1});

    unsigned char *px = layer_capture(world, "layer_near_over_far.png");
    test_int(layer_color(px, LAYER_SIZE / 2, LAYER_SIZE / 2), 1);
    test_int(layer_color(px, 2, 2), 2);
    test_int(layer_color(px, LAYER_SIZE - 3, LAYER_SIZE - 3), 2);
    stbi_image_free(px);

    ecs_fini(world);
}

/** A red box of the near layer draws up to 50 units; its green proxy in the far layer, the same
 * box shrunk by the scale, from 50 / scale. Near, the box covers the image; far, only the proxy
 * shows, as small as the box would be.
 */
void Layer_proxy_takes_over_by_distance(void) {
    layer_world_t l = layer_world(0);
    ecs_world_t *world = l.world;

    ecs_entity_t ship = layer_box(world, 0, 20, (Rgb){255, 0, 0});
    ecs_set(world, ship, Position, {0, 0, -10});
    ecs_set(world, ship, DrawRange, {.far_ = 50});
    ecs_entity_t proxy = layer_box(world, l.scene, 20, (Rgb){0, 255, 0});
    ecs_set(world, proxy, DrawRange, {.near_ = (float)(50 / LAYER_SCALE)});
    ecs_set(world, proxy, LayerFollow, {.source = ship, .scale = LAYER_SCALE});

    unsigned char *px = layer_capture(world, "layer_proxy_near.png");
    test_int(layer_color(px, LAYER_SIZE / 2, LAYER_SIZE / 2), 1);
    test_int(layer_color(px, 2, 2), 1);
    stbi_image_free(px);

    ecs_set(world, ship, Position, {0, 0, -100});
    px = layer_capture(world, "layer_proxy_far.png");
    test_int(layer_color(px, LAYER_SIZE / 2, LAYER_SIZE / 2), 2);
    test_int(layer_color(px, 2, 2), 0);
    stbi_image_free(px);

    ecs_fini(world);
}
