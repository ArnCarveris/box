/**
 * @file ConsoleSyntax.c
 * @brief Coloring of command lines in the console checked on the rendered pixels.
 */

#include <box.h>
#include <bake_test.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

#define SYNTAX_INPUT "console.ui.screen.stack.panel.content.input"

/** Create a headless world with a surface and open the console.
 *
 * @return The world
 */
static ecs_world_t* syntax_world(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    Console *c = ecs_singleton_get_mut(world, Console);
    c->open = true;
    ecs_singleton_modified(world, Console);
    ecs_progress(world, 0);

    return world;
}

/** Run frames until the synthetic input queue is empty, then one more.
 *
 * @param world The world
 */
static void syntax_flush(
    ecs_world_t *world)
{
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    ecs_progress(world, 0);
}

/** Type text into the input line of the console.
 *
 * @param world The world
 * @param text The text
 */
static void syntax_type(
    ecs_world_t *world,
    const char *text)
{
    box_input_key_type(world, text, 1);
    syntax_flush(world);
}

/** Get the element of the prompt and the input line.
 *
 * @param world The world
 * @return The element
 */
static ecs_entity_t syntax_before(
    ecs_world_t *world)
{
    return ecs_lookup(world, SYNTAX_INPUT ".line");
}

/** Count the pixels of a region close to a color.
 *
 * @param px The pixels, RGBA
 * @param w Width of the image
 * @param x0 Left of the region
 * @param y0 Top of the region
 * @param x1 Right of the region
 * @param y1 Bottom of the region
 * @param color The color
 * @return Number of pixels within a small distance of the color
 */
static int32_t syntax_pixels(
    const unsigned char *px,
    int32_t w,
    int32_t x0,
    int32_t y0,
    int32_t x1,
    int32_t y1,
    rgb color)
{
    int32_t x, y, result = 0;
    for (y = y0; y < y1; y ++) {
        for (x = x0; x < x1; x ++) {
            const unsigned char *p = &px[(y * w + x) * 4];
            result += abs((int)p[0] - color.r) < 24 && abs((int)p[1] - color.g) < 24 &&
                abs((int)p[2] - color.b) < 24;
        }
    }

    return result;
}

void ConsoleSyntax_capture(void) {
    // ui/console_syntax
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity(world, { .name = "things.alpha" });
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360,
        .write_to_file = "console_syntax.png", .resolution_scale = 1});
    Console *c = ecs_singleton_get_mut(world, Console);
    c->open = true;
    c->background = (rgba){0, 0, 0, 255};
    c->input = (rgb){255, 255, 255};
    c->command = (rgb){255, 255, 255};
    c->syntax.name = (rgb){0, 255, 0};
    c->syntax.entity = (rgb){255, 0, 255};
    c->syntax.number = (rgb){255, 255, 0};
    ecs_singleton_modified(world, Console);
    ecs_progress(world, 0);
    ecs_os_free(box_console_run(world, "ls things.alpha", NULL));
    ecs_os_free(box_console_run(world, "logs error 7", NULL));
    syntax_type(world, "get things.alpha");
    int32_t i;
    for (i = 0; i < 100; i ++) {
        const TextBounds *b = ecs_get(world, syntax_before(world), TextBounds);
        if (b && b->width > 0) {
            break;
        }

        ecs_progress(world, 0);
    }

    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/console_syntax.png",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, 640);
    int32_t green = syntax_pixels(px, w, 0, 330, 320, 360, (rgb){0, 255, 0});
    int32_t magenta = syntax_pixels(px, w, 0, 330, 320, 360, (rgb){255, 0, 255});
    int32_t echo_green = syntax_pixels(px, w, 0, 0, 320, 330, (rgb){0, 255, 0});
    int32_t echo_magenta = syntax_pixels(px, w, 0, 0, 320, 330, (rgb){255, 0, 255});
    int32_t echo_yellow = syntax_pixels(px, w, 0, 0, 320, 330, (rgb){255, 255, 0});
    test_assert(green > 10);
    test_assert(magenta > 10);
    test_assert(echo_green > 10);
    test_assert(echo_magenta > 10);
    test_assert(echo_yellow > 3);
    test_int(syntax_pixels(px, w, 320, 0, 640, 360, (rgb){0, 255, 0}), 0);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}
