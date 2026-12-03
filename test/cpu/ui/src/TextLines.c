/**
 * @file TextLines.c
 * @brief Text: small sizes, kerning pairs and line break edge cases.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "render.h"
#include <box_render_null.h>

void TextLines_small_sizes_scale_linearly(void) {
    // ui_fixes/text_tests
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    float sizes[5] = { 6, 8, 10, 12, 14 };
    ecs_entity_t texts[5];
    int32_t i;
    for (i = 0; i < 5; i ++) {
        texts[i] = ecs_new(world);
        ecs_set(world, texts[i], Text, {.value = "Hello world", .size = sizes[i],
            .font = ecs_lookup(world, "box.text.DefaultFont")});
    }

    ecs_progress(world, 0);

    const TextBounds *ref = ecs_get(world, texts[4], TextBounds);
    test_assert(ref->width > 14 * 3);
    for (i = 0; i < 4; i ++) {
        const TextBounds *b = ecs_get(world, texts[i], TextBounds);
        test_assert(b->width > 0);
        test_assert(fabsf(b->width / sizes[i] - ref->width / 14) < 0.01f * ref->width / 14);
        test_assert(fabsf(b->height / sizes[i] - ref->height / 14) < 0.01f * ref->height / 14);
    }

    ecs_fini(world);
}

void TextLines_kerning_pairs(void) {
    // ui_fixes/text_tests
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    const char *pairs[][3] = {
        { "To", "T", "o" }, { "WA", "W", "A" }, { "LT", "L", "T" }, { "Ty", "T", "y" },
        { "nn", "n", "n" }, { "AV", "A", "V" }, { "HH", "H", "H" }
    };
    ecs_entity_t texts[7][3];
    int32_t i, j;
    for (i = 0; i < 7; i ++) {
        for (j = 0; j < 3; j ++) {
            texts[i][j] = ecs_new(world);
            ecs_set(world, texts[i][j], Text, {.value = ECS_CONST_CAST(char*, pairs[i][j]),
                .size = 100, .font = ecs_lookup(world, "box.text.DefaultFont")});
        }
    }

    ecs_progress(world, 0);

    for (i = 0; i < 7; i ++) {
        float pair = ecs_get(world, texts[i][0], TextBounds)->width;
        float apart = ecs_get(world, texts[i][1], TextBounds)->width +
            ecs_get(world, texts[i][2], TextBounds)->width;
        test_flt(pair, i < 5 ? apart - 5 : apart);
    }

    ecs_entity_t line = ecs_new(world);
    ecs_set(world, line, Text, {.value = "oooo", .size = 100,
        .font = ecs_lookup(world, "box.text.DefaultFont")});
    float oooo = ecs_get(world, line, TextBounds)->width;
    ecs_entity_t split = ecs_new(world);
    ecs_set(world, split, Text, {.value = "T\noooo", .size = 100,
        .font = ecs_lookup(world, "box.text.DefaultFont")});
    test_flt(ecs_get(world, split, TextBounds)->width, oooo);

    ecs_fini(world);
}

void TextLines_line_break_edges(void) {
    // ui_fixes/text_tests
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    const char *values[] = {
        "ab", "a\n\nb", "\nab", "a\nb", "a\r\nb", "a b", "a\tb", "   ", "abc"
    };
    ecs_entity_t texts[9];
    int32_t i;
    for (i = 0; i < 9; i ++) {
        texts[i] = ecs_new(world);
        ecs_set(world, texts[i], Text, {.value = ECS_CONST_CAST(char*, values[i]), .size = 20,
            .line_height = 25, .font = ecs_lookup(world, "box.text.DefaultFont")});
    }

    ecs_entity_t narrow = ecs_new(world);
    ecs_set(world, narrow, Text, {.value = "abc", .size = 20, .line_height = 25, .width = 1,
        .font = ecs_lookup(world, "box.text.DefaultFont")});
    ecs_progress(world, 0);

    const TextBounds *b[9];
    for (i = 0; i < 9; i ++) {
        b[i] = ecs_get(world, texts[i], TextBounds);
    }

    test_flt(b[0]->height, 25);
    test_flt(b[1]->height, 75);
    test_flt(b[2]->height, 50);
    test_flt(b[2]->width, b[0]->width);
    test_flt(b[3]->height, 50);
    test_flt(b[4]->height, b[3]->height);
    test_flt(b[4]->width, b[3]->width);
    test_flt(b[6]->width, b[5]->width);
    test_flt(b[7]->width, 0);
    test_flt(b[7]->height, 25);

    const TextBounds *nb = ecs_get(world, narrow, TextBounds);
    float abc = b[8]->width;
    test_flt(nb->height, 75);
    test_assert(nb->width < abc * 0.6f);

    ecs_entity_t exact = ecs_new(world);
    ecs_set(world, exact, Text, {.value = "abc abc", .size = 20, .line_height = 25,
        .font = ecs_lookup(world, "box.text.DefaultFont")});
    float measured = ecs_get(world, exact, TextBounds)->width;
    ecs_set(world, exact, Text, {.value = "abc abc", .size = 20, .line_height = 25,
        .width = measured, .font = ecs_lookup(world, "box.text.DefaultFont")});
    test_flt(ecs_get(world, exact, TextBounds)->height, 25);
    test_flt(ecs_get(world, exact, TextBounds)->width, measured);
    ecs_set(world, exact, Text, {.value = "abc abc", .size = 20, .line_height = 25,
        .width = measured - 0.25f, .font = ecs_lookup(world, "box.text.DefaultFont")});
    test_flt(ecs_get(world, exact, TextBounds)->height, 50);

    ecs_entity_t spaced = ecs_new(world);
    ecs_set(world, spaced, Text, {.value = "abc        abc", .size = 20, .line_height = 25,
        .width = abc + 2, .font = ecs_lookup(world, "box.text.DefaultFont")});
    test_flt(ecs_get(world, spaced, TextBounds)->height, 50);
    test_flt(ecs_get(world, spaced, TextBounds)->width, abc);

    ecs_entity_t tabbed = ecs_new(world);
    ecs_set(world, tabbed, Text, {.value = "abc\tabc", .size = 20, .line_height = 25,
        .width = abc + 2, .font = ecs_lookup(world, "box.text.DefaultFont")});
    test_flt(ecs_get(world, tabbed, TextBounds)->height, 50);
    test_flt(ecs_get(world, tabbed, TextBounds)->width, abc);

    ecs_fini(world);
}
