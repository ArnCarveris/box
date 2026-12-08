/**
 * @file Text.c
 * @brief The Text section of the widget gallery checked on the pixels of the window: a capture of
 * a field with a selection.
 */

#include "gallery.h"
#include "render.h"
#include <bake_test.h>
#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

/** File the window writes for the capture */
#define TEXT_CAPTURE "text_selection.png"

/** Get a private part the engine built inside the TextEdit of a gallery field.
 *
 * @param world The world
 * @param path Path of the field element, the one with the TextEdit
 * @param caret Whether to get the caret Rect, else the Text
 * @return The part
 */
static ecs_entity_t text_part_of(
    ecs_world_t *world,
    const char *path,
    bool caret)
{
    ecs_entity_t field = ecs_lookup(world, path), content = 0, result = 0;
    int32_t i;
    test_assert(field != 0);
    ecs_iter_t it = ecs_children(world, field);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            content = ecs_has_id(world, it.entities[i], ClipChildren) ? it.entities[i] : content;
        }
    }

    test_assert(content != 0);
    it = ecs_children(world, content);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t c = it.entities[i];
            const Position *p = ecs_get(world, c, Position);
            bool match = caret ? !ecs_has(world, c, Text) && p && p->z > 2 :
                ecs_has(world, c, Text);
            result = match ? c : result;
        }
    }

    test_assert(result != 0);

    return result;
}

/** Type text and run the input.
 *
 * @param world The world
 * @param s The terminal session
 * @param text The text, quoted as the key_type command takes it
 */
static void text_type(
    ecs_world_t *world,
    ecs_entity_t s,
    const char *text)
{
    ecs_os_free(gallery_run(world, s, "key_type %s", text));
    gallery_settle(world, s);
}

void Text_capture_selection(void) {
    // widgets/text
    ecs_entity_t s = 0;
    ecs_world_t *world = gallery_load(&s);
    ecs_entity_t window = ecs_lookup(world, "window");
    int32_t i, w = 0, h = 0, n = 0, selected = 0, caret = 0;

    UiTheme *theme = ecs_get_mut(world, ecs_lookup(world, "box.ui.theme"), UiTheme);
    theme->caret_blink = 0;
    ecs_modified(world, ecs_lookup(world, "box.ui.theme"), UiTheme);
    gallery_click(world, s, TEXT ".name.field", 0, 0, TEXT ".name.field");
    text_type(world, s, "\"Grace Hopper\"");
    ecs_os_free(gallery_run(world, s, "key_down ShiftLeft"));
    for (i = 0; i < 6; i ++) {
        gallery_key(world, s, "Left");
    }

    ecs_os_free(gallery_run(world, s, "key_up ShiftLeft"));
    gallery_settle(world, s);
    gallery_expect(world, s, "get " TEXT ".name.field box.ui.TextEditStatus",
        "{\"caret\":6, \"anchor\":12, \"scroll\":0, \"focused\":true, \"scroll_y\":0, "
        "\"line\":0, \"column\":6, \"lines\":1, \"line_height\":17.0100002289}");

    /* The capture reads pixels: render the window at its full size, which the gallery of the
     * tests divides */
    Surface *surface = ecs_get_mut(world, window, Surface);
    surface->write_to_file = ecs_os_strdup(TEXT_CAPTURE);
    surface->resolution_scale = 1.0f;
    ecs_modified(world, window, Surface);
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
    }

    box_render_sync(world);
    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir,
        TEXT_CAPTURE);
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    const SurfaceStatus *ss = ecs_get(world, window, SurfaceStatus);
    test_int(w, ss->width);
    test_int(h, ss->height);

    const WorldTransform *t = ecs_get(world, ecs_lookup(world, TEXT ".name.field"),
        WorldTransform);
    const LayoutBounds *b = ecs_get(world, ecs_lookup(world, TEXT ".name.field"), LayoutBounds);
    float scale = (float)w / (float)ss->point_width;
    int32_t x0 = (int32_t)(((float)ss->point_width * 0.5f + t->position[0] - b->width * 0.5f) * scale);
    int32_t x1 = (int32_t)(((float)ss->point_width * 0.5f + t->position[0] + b->width * 0.5f) * scale);
    int32_t y = (int32_t)(((float)ss->point_height * 0.5f - t->position[1] - 6) * scale);
    for (i = x0; i < x1; i ++) {
        const unsigned char *c = &px[(y * w + i) * 4];
        selected += abs(c[0] - 60) < 12 && abs(c[1] - 104) < 12 && abs(c[2] - 84) < 12;
        caret += c[0] > 200 && c[1] > 200 && c[2] > 200;
    }

    const WorldTransform *ct = ecs_get(world, text_part_of(world, TEXT ".name.field", true),
        WorldTransform);
    const Rect *cr = ecs_get(world, text_part_of(world, TEXT ".name.field", true), Rect);
    test_assert(ct != NULL);
    test_assert(cr != NULL);
    test_assert(cr->width > 0);
    int32_t cx = (int32_t)(((float)ss->point_width * 0.5f + ct->position[0]) * scale);
    int32_t cy = (int32_t)(((float)ss->point_height * 0.5f - ct->position[1]) * scale);
    int32_t half = (int32_t)(cr->height * 0.5f * scale) - 1, r;
    for (r = cy - half; r <= cy + half; r ++) {
        int32_t best = 0, d;
        for (d = -1; d <= 1; d ++) {
            const unsigned char *c = &px[(r * w + cx + d) * 4];
            best = c[0] + c[1] + c[2] > best ? c[0] + c[1] + c[2] : best;
        }

        caret += best > 3 * 150;
    }

    test_assert(selected > 20);
    test_int(caret, 2 * half + 1);
    stbi_image_free(px);
    ecs_os_free(path);

    ecs_fini(world);
}
