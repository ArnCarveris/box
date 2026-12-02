/**
 * @file ScrollFloat.c
 * @brief A scroll view shows only the rows in view; a floating element draws above the other
 * elements and outside the clip of its ancestors, a clipped overlay above its siblings and inside
 * that clip.
 */

#include <box.h>
#include <bake_test.h>
#include <stdlib.h>
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

/** Create a headless world with an orthographic UI camera of 1 point per pixel, a view that
 * clears to black and a 64x64 surface that writes a file every frame.
 *
 * @param file The file of the surface
 * @return The world
 */
static ecs_world_t* sf_world(
    const char *file)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 100});
    ecs_set(world, camera, Camera, {.ortho = true, .ortho_scale = 1, .near_ = 0.1f,
        .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 64,
        .write_to_file = ECS_CONST_CAST(char*, file), .resolution_scale = 1});

    return world;
}

/** Render frames and load the image a surface wrote.
 *
 * @param world The world
 * @param file The file of the surface
 * @param frames Frames to render
 * @return The pixels, RGBA, free with stbi_image_free
 */
static unsigned char* sf_render(
    ecs_world_t *world,
    const char *file,
    int32_t frames)
{
    int32_t i;
    int w = 0, h = 0, n = 0;
    for (i = 0; i < frames; i ++) {
        ecs_progress(world, 0);
    }

    box_render_sync(world);
    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir, file);
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    ecs_os_free(path);
    test_assert(px != NULL);

    return px;
}

/** Get a pixel of a 64 pixel wide image.
 *
 * @param px The pixels
 * @param x The column
 * @param y The row
 * @return The pixel
 */
static const unsigned char* sf_at(
    const unsigned char *px,
    int32_t x,
    int32_t y)
{
    return &px[(y * 64 + x) * 4];
}

/** Check whether a pixel is mostly one channel.
 *
 * @param c The pixel
 * @param channel 0 for red, 1 for green, 2 for blue
 * @return Whether the channel is above 128 and the others below 64
 */
static bool sf_is(
    const unsigned char *c,
    int32_t channel)
{
    int32_t i;
    bool result = c[channel] > 128;
    for (i = 0; i < 3; i ++) {
        result = result && (i == channel || c[i] < 64);
    }

    return result;
}

/** Check whether a pixel is black.
 *
 * @param c The pixel
 * @return Whether every channel is below 3
 */
static bool sf_black(
    const unsigned char *c)
{
    return c[0] < 3 && c[1] < 3 && c[2] < 3;
}

/** Create a 20x20 scroll view at the origin with five 20x10 rows, green and red in turn.
 *
 * @param world The world
 * @param y The scroll offset
 * @return The view
 */
static ecs_entity_t sf_list(
    ecs_world_t *world,
    float y)
{
    ecs_entity_t result = ecs_new(world);
    ecs_set(world, result, Position, {0, 0, 0});
    ecs_set(world, result, Rect, {20, 20});
    ecs_set(world, result, Rgb, {0, 0, 0});
    ecs_set(world, result, Layout, { .direction = DirectionColumn });
    ecs_set(world, result, LayoutItem, {
        .width = { SizeModeFixed, 20 }, .height = { SizeModeFixed, 20 } });
    ecs_set(world, result, LayoutScroll, { .y = y, .vertical = true });
    ecs_add_id(world, result, ClipChildren);
    int32_t i;
    for (i = 0; i < 5; i ++) {
        ecs_entity_t row = ecs_new_w_pair(world, EcsChildOf, result);
        ecs_set(world, row, Rect, {20, 10});
        if (i % 2) {
            ecs_set(world, row, Rgb, {255, 0, 0});
        } else {
            ecs_set(world, row, Rgb, {0, 255, 0});
        }
    }

    return result;
}

void ScrollFloat_scrolled_list_shows_rows_in_view(void) {
    ecs_world_t *world = sf_world("scroll.png");
    ecs_entity_t list = sf_list(world, 10);
    unsigned char *px = sf_render(world, "scroll.png", 2);
    int32_t x, y;

    /* Rows 1 (red) and 2 (green) fill the view, nothing shows outside it */
    for (y = 0; y < 64; y ++) {
        for (x = 0; x < 64; x ++) {
            const unsigned char *c = sf_at(px, x, y);
            if (x < 22 || x >= 42 || y < 22 || y >= 42) {
                test_assert(sf_black(c));
            } else if (y < 32) {
                test_assert(sf_is(c, 0));
            } else {
                test_assert(sf_is(c, 1));
            }
        }
    }

    stbi_image_free(px);

    /* At 25 the bottom half of row 2, row 3 and the top half of row 4 show */
    ecs_set(world, list, LayoutScroll, { .y = 25, .vertical = true });
    px = sf_render(world, "scroll.png", 1);
    for (x = 22; x < 42; x ++) {
        for (y = 22; y < 27; y ++) {
            test_assert(sf_is(sf_at(px, x, y), 1));
        }

        for (y = 27; y < 37; y ++) {
            test_assert(sf_is(sf_at(px, x, y), 0));
        }

        for (y = 37; y < 42; y ++) {
            test_assert(sf_is(sf_at(px, x, y), 1));
        }

        test_assert(sf_black(sf_at(px, x, 21)));
        test_assert(sf_black(sf_at(px, x, 42)));
    }

    stbi_image_free(px);
    ecs_fini(world);
}

/** Create a scroll view whose button opens a floating list below and right of the view, and a
 * later sibling the list overlaps.
 *
 * The view covers x -20..0 and y 0..20, the 30x30 list x -20..10 and y -20..10, the sibling x
 * 0..20 and y -20..0.
 *
 * @param world The world
 * @param list Receives the floating list
 * @return The sibling
 */
static ecs_entity_t sf_dropdown(
    ecs_world_t *world,
    ecs_entity_t *list)
{
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, Position, {-10, 10, 0});
    ecs_set(world, view, Rect, {20, 20});
    ecs_set(world, view, Rgb, {0, 0, 0});
    ecs_set(world, view, Layout, { .direction = DirectionColumn });
    ecs_set(world, view, LayoutItem, {
        .width = { SizeModeFixed, 20 }, .height = { SizeModeFixed, 20 } });
    ecs_set(world, view, LayoutScroll, { .vertical = true });
    ecs_add_id(world, view, ClipChildren);
    ecs_entity_t button = ecs_new_w_pair(world, EcsChildOf, view);
    ecs_set(world, button, Rect, {20, 10});
    ecs_set(world, button, Rgb, {255, 0, 0});
    ecs_set(world, button, Layout, { .direction = DirectionColumn });
    ecs_set(world, button, LayoutItem, {
        .width = { SizeModeFixed, 20 }, .height = { SizeModeFixed, 10 } });
    *list = ecs_new_w_pair(world, EcsChildOf, button);
    ecs_set(world, *list, Rect, {30, 30});
    ecs_set(world, *list, Rgb, {0, 255, 0});
    ecs_set(world, *list, LayoutFloat, {
        .h = AlignLeft, .v = VAlignTop, .anchor_h = AlignLeft, .anchor_v = VAlignBottom });
    ecs_entity_t sibling = ecs_new(world);
    ecs_set(world, sibling, Position, {10, -10, 0});
    ecs_set(world, sibling, Rect, {20, 20});
    ecs_set(world, sibling, Rgb, {0, 0, 255});

    return sibling;
}

void ScrollFloat_float_draws_above_and_outside_clip(void) {
    ecs_world_t *world = sf_world("float.png");
    ecs_entity_t list;
    sf_dropdown(world, &list);
    unsigned char *px = sf_render(world, "float.png", 2);

    test_flt(ecs_get(world, list, Position)->x, 5);
    test_flt(ecs_get(world, list, Position)->y, -20);

    /* Over the sibling drawn after it */
    test_assert(sf_is(sf_at(px, 37, 42), 1));
    test_assert(sf_is(sf_at(px, 41, 51), 1));

    /* The sibling where the list does not reach */
    test_assert(sf_is(sf_at(px, 47, 42), 2));

    /* Below the view, outside its clip */
    test_assert(sf_is(sf_at(px, 22, 42), 1));
    test_assert(sf_is(sf_at(px, 22, 51), 1));

    /* Inside the view, over the rest of its content */
    test_assert(sf_is(sf_at(px, 22, 27), 1));
    test_assert(sf_is(sf_at(px, 22, 18), 0));

    /* Nothing past the list */
    test_assert(sf_black(sf_at(px, 22, 53)));
    test_assert(sf_black(sf_at(px, 43, 30)));

    stbi_image_free(px);
    ecs_fini(world);
}

/** Add a 20x10 row of a color to a view.
 *
 * @param world The world
 * @param view The view
 * @param r Red
 * @param g Green
 * @param b Blue
 */
static void sf_row(
    ecs_world_t *world,
    ecs_entity_t view,
    uint8_t r,
    uint8_t g,
    uint8_t b)
{
    ecs_entity_t row = ecs_new_w_pair(world, EcsChildOf, view);
    ecs_set(world, row, Rect, {20, 10});
    ecs_set(world, row, Rgb, {r, g, b});
}

void ScrollFloat_clip_overlay_draws_over_content_inside_clip(void) {
    ecs_world_t *world = sf_world("overlay.png");

    /* A 20x20 scroll view at the origin, x and y -10..10, with a 6x40 green clipped overlay
     * along its right edge, x 4..10 and y -20..20, as its first child and a red row after it */
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, Position, {0, 0, 0});
    ecs_set(world, view, Rect, {20, 20});
    ecs_set(world, view, Rgb, {0, 0, 0});
    ecs_set(world, view, Layout, { .direction = DirectionColumn });
    ecs_set(world, view, LayoutItem, {
        .width = { SizeModeFixed, 20 }, .height = { SizeModeFixed, 20 } });
    ecs_set(world, view, LayoutScroll, { .vertical = true });
    ecs_add_id(world, view, ClipChildren);
    ecs_entity_t overlay = ecs_new_w_pair(world, EcsChildOf, view);
    ecs_set(world, overlay, Rect, {6, 40});
    ecs_set(world, overlay, Rgb, {0, 255, 0});
    ecs_set(world, overlay, LayoutFloat, { .h = AlignRight, .v = VAlignMiddle,
        .anchor_h = AlignRight, .anchor_v = VAlignMiddle, .clip = true });
    sf_row(world, view, 255, 0, 0);
    unsigned char *px = sf_render(world, "overlay.png", 2);

    test_flt(ecs_get(world, overlay, Position)->x, 7);
    test_flt(ecs_get(world, overlay, Position)->y, 0);

    /* Over the row after it, and the row where it does not reach */
    test_assert(sf_is(sf_at(px, 39, 27), 1));
    test_assert(sf_is(sf_at(px, 25, 27), 0));
    test_assert(sf_is(sf_at(px, 39, 37), 1));
    test_assert(sf_black(sf_at(px, 25, 37)));

    /* Clipped by the view above and below it */
    test_assert(sf_black(sf_at(px, 39, 18)));
    test_assert(sf_black(sf_at(px, 39, 46)));
    stbi_image_free(px);

    /* Blue rows added at runtime, scrolled into view, stay under it and do not move it */
    sf_row(world, view, 0, 0, 255);
    sf_row(world, view, 0, 0, 255);
    ecs_set(world, view, LayoutScroll, { .y = 10, .vertical = true });
    px = sf_render(world, "overlay.png", 2);
    test_flt(ecs_get(world, view, LayoutContent)->y, 10);
    test_flt(ecs_get(world, overlay, Position)->x, 7);
    test_flt(ecs_get(world, overlay, Position)->y, 0);
    test_assert(sf_is(sf_at(px, 39, 27), 1));
    test_assert(sf_is(sf_at(px, 39, 37), 1));
    test_assert(sf_is(sf_at(px, 25, 27), 2));
    test_assert(sf_is(sf_at(px, 25, 37), 2));
    test_assert(sf_black(sf_at(px, 39, 18)));
    test_assert(sf_black(sf_at(px, 39, 46)));
    stbi_image_free(px);

    /* Without clip it is a regular float and leaves the view */
    ecs_set(world, overlay, LayoutFloat, { .h = AlignRight, .v = VAlignMiddle,
        .anchor_h = AlignRight, .anchor_v = VAlignMiddle });
    px = sf_render(world, "overlay.png", 2);
    test_assert(sf_is(sf_at(px, 39, 18), 1));
    test_assert(sf_is(sf_at(px, 39, 46), 1));
    test_assert(sf_is(sf_at(px, 39, 27), 1));
    test_assert(sf_is(sf_at(px, 25, 27), 2));
    stbi_image_free(px);

    /* With clip again the view clips it again */
    ecs_set(world, overlay, LayoutFloat, { .h = AlignRight, .v = VAlignMiddle,
        .anchor_h = AlignRight, .anchor_v = VAlignMiddle, .clip = true });
    px = sf_render(world, "overlay.png", 2);
    test_assert(sf_black(sf_at(px, 39, 18)));
    test_assert(sf_black(sf_at(px, 39, 46)));
    test_assert(sf_is(sf_at(px, 39, 27), 1));
    test_assert(sf_is(sf_at(px, 25, 27), 2));

    stbi_image_free(px);
    ecs_fini(world);
}
