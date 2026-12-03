/**
 * @file Text.c
 * @brief Text: measurement, line breaks, UTF-8 decoding, font changes and the draws of spans.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <fcntl.h>
#include <sys/stat.h>
#include "../../../../src/posix.h"
#include "render.h"
#include <text.h>
#include <box_render_null.h>
#include "stats.h"
#include "../app/watch.h"

void Text_measure(void) {
    // ui/text
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t font = ecs_lookup(world, "box.text.DefaultFont");

    ecs_entity_t small = ecs_new(world);
    ecs_set(world, small, Text, {.value = "Hello world", .size = 16, .font = font});
    ecs_entity_t large = ecs_new(world);
    ecs_set(world, large, Text, {.value = "Hello world", .size = 32, .font = font});
    ecs_entity_t empty = ecs_new(world);
    ecs_set(world, empty, Text, {.value = "", .size = 16, .font = font});
    ecs_entity_t none = ecs_new(world);
    ecs_set(world, none, Text, {.size = 16, .font = font});
    ecs_entity_t one = ecs_new(world);
    ecs_set(world, one, Text, {.value = "short", .size = 20, .font = font});
    ecs_entity_t wide = ecs_new(world);
    ecs_set(world, wide, Text, {.value = "a much longer line", .size = 20, .font = font});
    ecs_entity_t two = ecs_new(world);
    ecs_set(world, two, Text, {.value = "short\na much longer line", .size = 20, .font = font});
    ecs_entity_t three = ecs_new(world);
    ecs_set(world, three, Text, {.value = "a\nb\nc", .size = 20, .line_height = 30,
        .font = font});
    ecs_entity_t row = ecs_new(world);
    ecs_set(world, row, Layout, {.direction = DirectionRow, .spacing = 10});
    ecs_entity_t a = ecs_new_w_pair(world, EcsChildOf, row);
    ecs_set(world, a, Text, {.value = "first", .size = 16, .font = font});
    ecs_entity_t b = ecs_new_w_pair(world, EcsChildOf, row);
    ecs_set(world, b, Text, {.value = "second\nline", .size = 16, .font = font});
    ecs_progress(world, 0);

    /* A line scales with the size */
    const TextBounds *ts = ecs_get(world, small, TextBounds);
    const TextBounds *tl = ecs_get(world, large, TextBounds);
    test_assert(ts != NULL);
    test_assert(tl != NULL);
    test_assert(ts->width > 16 * 3);
    test_assert(ts->width < 16 * 11);
    test_assert(ts->height >= 16);
    test_assert(ts->height < 16 * 2);
    test_assert(fabsf(tl->width - 2 * ts->width) < 0.01f * tl->width);
    test_assert(fabsf(tl->height - 2 * ts->height) < 0.01f * tl->height);

    /* Empty and missing values measure nothing */
    test_flt(ecs_get(world, empty, TextBounds)->width, 0);
    test_flt(ecs_get(world, empty, TextBounds)->height, 0);
    test_flt(ecs_get(world, none, TextBounds)->width, 0);
    test_flt(ecs_get(world, none, TextBounds)->height, 0);
    ecs_set(world, empty, Text, {.value = "x", .size = 16, .font = font});
    test_assert(ecs_get(world, empty, TextBounds)->width > 0);
    ecs_set(world, empty, Text, {.value = "", .size = 16, .font = font});
    test_flt(ecs_get(world, empty, TextBounds)->width, 0);

    /* Lines stack and the widest line sets the width */
    const TextBounds *b1 = ecs_get(world, one, TextBounds);
    const TextBounds *bw = ecs_get(world, wide, TextBounds);
    const TextBounds *b2 = ecs_get(world, two, TextBounds);
    test_flt(b2->height, 2 * b1->height);
    test_flt(b2->width, bw->width);
    test_flt(ecs_get(world, three, TextBounds)->height, 90);

    /* A layout sizes its text children by their bounds */
    const TextBounds *ta = ecs_get(world, a, TextBounds);
    const TextBounds *tb = ecs_get(world, b, TextBounds);
    const LayoutBounds *l = ecs_get(world, row, LayoutBounds);
    test_flt(l->width, ta->width + tb->width + 10);
    test_flt(l->height, tb->height);
    test_flt(ecs_get(world, a, LayoutBounds)->width, ta->width);
    ecs_set(world, a, Text, {.value = "first and longer", .size = 16, .font = font});
    ecs_progress(world, 0);
    ta = ecs_get(world, a, TextBounds);
    test_flt(ecs_get(world, row, LayoutBounds)->width, ta->width + tb->width + 10);

    ecs_fini(world);
}

void Text_zero_literal_draws_nothing(void) {
    // engine_core/zero_values
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t literal = ecs_new(world);
    ecs_set(world, literal, Text, {.value = "Hello"});
    ecs_entity_t constructed = ecs_new(world);
    ecs_add(world, constructed, Text);
    const Text *t = ecs_get(world, constructed, Text);
    test_flt(t->size, 16);
    test_uint(t->font, ecs_lookup(world, "box.text.DefaultFont"));
    ecs_get_mut(world, constructed, Text)->value = ecs_os_strdup("Hello");
    ecs_modified(world, constructed, Text);
    ecs_progress(world, 0);

    test_flt(ecs_get(world, literal, TextBounds)->width, 0);
    test_flt(ecs_get(world, literal, TextBounds)->height, 0);
    test_assert(ecs_get(world, constructed, TextBounds)->width > 0);

    ecs_fini(world);
}

void Text_trailing_spaces_not_measured(void) {
    // ui/text
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t plain = ecs_new(world);
    ecs_set(world, plain, Text, {.value = "word", .size = 20,
        .font = ecs_lookup(world, "box.text.DefaultFont")});
    ecs_entity_t trailing = ecs_new(world);
    ecs_set(world, trailing, Text, {.value = "word   ", .size = 20,
        .font = ecs_lookup(world, "box.text.DefaultFont")});
    ecs_entity_t leading = ecs_new(world);
    ecs_set(world, leading, Text, {.value = "   word", .size = 20,
        .font = ecs_lookup(world, "box.text.DefaultFont")});
    ecs_progress(world, 0);

    float w = ecs_get(world, plain, TextBounds)->width;
    test_flt(ecs_get(world, trailing, TextBounds)->width, w);
    test_assert(ecs_get(world, leading, TextBounds)->width > w + 10);

    ecs_fini(world);
}

void Text_wrap_between_words(void) {
    // ui/text
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t pair = ecs_new(world);
    ecs_set(world, pair, Text, {.value = "abc abc", .size = 20,
        .font = ecs_lookup(world, "box.text.DefaultFont")});
    ecs_entity_t line = ecs_new(world);
    ecs_set(world, line, Text, {.value = "abc abc abc abc", .size = 20,
        .font = ecs_lookup(world, "box.text.DefaultFont")});
    ecs_progress(world, 0);

    const TextBounds *bp = ecs_get(world, pair, TextBounds);
    float width = bp->width + 2;
    float height = bp->height;
    test_assert(ecs_get(world, line, TextBounds)->height == height);

    ecs_entity_t wrapped = ecs_new(world);
    ecs_set(world, wrapped, Text, {
        .value = "abc abc abc abc", .size = 20, .width = width,
            .font = ecs_lookup(world, "box.text.DefaultFont")});
    const TextBounds *bw = ecs_get(world, wrapped, TextBounds);
    test_flt(bw->height, 2 * height);
    test_assert(bw->width <= width);
    test_assert(bw->width > width * 0.5f);

    ecs_set(world, wrapped, Text, {
        .value = "abc abc abc abc", .size = 20, .width = width * 0.6f,
            .font = ecs_lookup(world, "box.text.DefaultFont")});
    bw = ecs_get(world, wrapped, TextBounds);
    test_flt(bw->height, 4 * height);
    test_assert(bw->width <= width * 0.6f);

    ecs_fini(world);
}

void Text_wrap_long_word(void) {
    // ui/text
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t whole = ecs_new(world);
    ecs_set(world, whole, Text, {.value = "abcdefghijklmnop", .size = 20,
        .font = ecs_lookup(world, "box.text.DefaultFont")});
    ecs_progress(world, 0);
    const TextBounds *b = ecs_get(world, whole, TextBounds);
    float width = b->width, height = b->height;

    ecs_entity_t broken = ecs_new(world);
    ecs_set(world, broken, Text, {
        .value = "abcdefghijklmnop", .size = 20, .width = width / 3,
            .font = ecs_lookup(world, "box.text.DefaultFont")});
    b = ecs_get(world, broken, TextBounds);
    test_assert(b->width <= width / 3);
    test_assert(b->height >= 3 * height);
    test_assert(b->height <= 4 * height);

    ecs_fini(world);
}

void Text_size_change_relayouts(void) {
    // ui/text
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Text, {.value = "Resize me", .size = 10,
        .font = ecs_lookup(world, "box.text.DefaultFont")});
    ecs_progress(world, 0);
    float w = ecs_get(world, e, TextBounds)->width;
    test_assert(w > 0);

    Text *text = ecs_get_mut(world, e, Text);
    text->size = 30;
    ecs_modified(world, e, Text);
    test_assert(fabsf(ecs_get(world, e, TextBounds)->width - 3 * w) < 0.01f * w);

    ecs_fini(world);
}

void Text_font_change_reloads(void) {
    // ui/text
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t font = ecs_new(world);
    ecs_set(world, font, Font, {.path = "test/assets/fonts/missing.ttf"});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Text, {.value = "Fonts", .size = 20, .font = font});
    ecs_log_set_level(-4);
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    const FontStatus *status = ecs_get(world, font, FontStatus);
    test_assert(status != NULL);
    test_int(status->state, LoadFailed);
    test_assert(status->error != NULL);
    test_flt(ecs_get(world, e, TextBounds)->width, 0);

    ecs_set(world, font, Font, {.path = "test/assets/fonts/B612-Regular.ttf"});
    ecs_progress(world, 0);
    status = ecs_get(world, font, FontStatus);
    test_int(status->state, LoadReady);
    test_int(status->revision, 1);
    float w = ecs_get(world, e, TextBounds)->width;
    test_assert(w > 0);

    ecs_set(world, font, Font, {.path = "test/assets/fonts/missing.ttf"});
    ecs_progress(world, 0);
    status = ecs_get(world, font, FontStatus);
    test_int(status->state, LoadFailed);
    test_int(status->revision, 1);
    test_flt(ecs_get(world, e, TextBounds)->width, w);

    ecs_set(world, e, Text, {.value = "Fonts", .size = 20,
        .font = ecs_lookup(world, "box.text.DefaultFont")});
    ecs_progress(world, 0);
    test_flt(ecs_get(world, e, TextBounds)->width, w);

    ecs_fini(world);
}

void Text_default_font_removed(void) {
    // ui/text
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t font = ecs_new(world);
    ecs_set(world, font, Font, {.path = "test/assets/fonts/B612-Regular.ttf"});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Text, {.value = "Fallback", .size = 20, .font = font});
    ecs_progress(world, 0);
    float w = ecs_get(world, e, TextBounds)->width;
    test_assert(w > 0);

    ecs_delete(world, font);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_flt(ecs_get(world, e, TextBounds)->width, w);

    ecs_fini(world);
}

void Text_script(void) {
    // ui/text
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    const char *code =
        "using box.text\n"
        "using box.layout\n"
        "label {\n"
        "  Text: {value: \"Scripted\", size: 24, align: Right}\n"
        "}\n";
    test_assert(ecs_script_run(world, "text", code, NULL) == 0);
    ecs_progress(world, 0);

    ecs_entity_t label = ecs_lookup(world, "label");
    test_assert(label != 0);
    const Text *text = ecs_get(world, label, Text);
    test_str(text->value, "Scripted");
    test_int(text->align, AlignRight);
    test_assert(ecs_get(world, label, TextBounds)->width > 24);

    ecs_fini(world);
}

void Text_oversized_warns_once_per_font(void) {
    // hardening/font_glyph_limit
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char *src = box_file_locate("test/assets/fonts/B612-Regular.ttf");
    test_assert(src != NULL);
    FILE *f = fopen(src, "rb");
    test_assert(f != NULL);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *data = ecs_os_malloc((ecs_size_t)size);
    test_int((long)fread(data, 1, (size_t)size, f), size);
    fclose(f);

    uint32_t head = 0, loca = 0, glyf = 0;
    int32_t i, tables = (data[4] << 8) | data[5];
    for (i = 0; i < tables; i ++) {
        const uint8_t *rec = data + 12 + i * 16;
        uint32_t off = ((uint32_t)rec[8] << 24) | (rec[9] << 16) | (rec[10] << 8) | rec[11];
        if (!memcmp(rec, "head", 4)) {
            head = off;
        } else if (!memcmp(rec, "loca", 4)) {
            loca = off;
        } else if (!memcmp(rec, "glyf", 4)) {
            glyf = off;
        }
    }

    test_assert(head && loca && glyf);
    test_int((data[head + 50] << 8) | data[head + 51], 0);
    int32_t glyphs[] = { 56, 34 };
    for (i = 0; i < 2; i ++) {
        uint32_t at = glyf + 2 * (uint32_t)((data[loca + 2 * glyphs[i]] << 8) |
            data[loca + 2 * glyphs[i] + 1]);
        data[at + 4] = 0x80;
        data[at + 5] = 0x00;
        data[at + 8] = 0x7f;
        data[at + 9] = 0xff;
    }

    char *path = flecs_asprintf("%s/oversized.ttf", ecs_singleton_get(world, AppStatus)->tmp_dir);
    f = fopen(path, "wb");
    test_assert(f != NULL);
    test_int((long)fwrite(data, 1, (size_t)size, f), size);
    fclose(f);

    ecs_entity_t t = ecs_shell_session_init(world, NULL);
    ecs_entity_t font = ecs_new(world);
    ecs_set(world, font, Font, {.path = path});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Text, {.value = "W", .size = 20, .font = font});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_set(world, e, Text, {.value = "WAW A", .size = 30, .font = font});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    int32_t warnings = 0;
    char *out = box_command_run(world, t, "logs warning 100", NULL);
    const char *p = out;
    while ((p = strstr(p, "larger than an atlas page"))) {
        warnings ++;
        p ++;
    }

    test_int(warnings, 1);
    test_assert(strstr(out, path) != NULL);
    ecs_os_free(out);

    ecs_entity_t font2 = ecs_new(world);
    ecs_set(world, font2, Font, {.path = path});
    ecs_entity_t e2 = ecs_new(world);
    ecs_set(world, e2, Text, {.value = "AW", .size = 20, .font = font2});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    warnings = 0;
    out = box_command_run(world, t, "logs warning 100", NULL);
    p = out;
    while ((p = strstr(p, "larger than an atlas page"))) {
        warnings ++;
        p ++;
    }

    test_int(warnings, 2);
    ecs_os_free(out);

    ecs_os_free(path);
    ecs_os_free(data);
    ecs_os_free(src);
    ecs_fini(world);
}

void Text_font_without_units_fails(void) {
    // hardening/font_glyph_limit
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char *src = box_file_locate("test/assets/fonts/B612-Regular.ttf");
    test_assert(src != NULL);
    FILE *f = fopen(src, "rb");
    test_assert(f != NULL);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *data = ecs_os_malloc((ecs_size_t)size);
    test_int((long)fread(data, 1, (size_t)size, f), size);
    fclose(f);

    uint32_t head = 0;
    int32_t i, tables = (data[4] << 8) | data[5];
    for (i = 0; i < tables; i ++) {
        const uint8_t *rec = data + 12 + i * 16;
        if (!memcmp(rec, "head", 4)) {
            head = ((uint32_t)rec[8] << 24) | (rec[9] << 16) | (rec[10] << 8) | rec[11];
        }
    }

    test_assert(head != 0);
    data[head + 18] = 0;
    data[head + 19] = 0;

    char *path = flecs_asprintf("%s/no_units.ttf", ecs_singleton_get(world, AppStatus)->tmp_dir);
    f = fopen(path, "wb");
    test_assert(f != NULL);
    test_int((long)fwrite(data, 1, (size_t)size, f), size);
    fclose(f);

    ecs_entity_t font = ecs_new(world);
    ecs_set(world, font, Font, {.path = path});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Text, {.value = "WA", .size = 20, .font = font});
    ecs_entity_t other = ecs_new(world);
    ecs_set(world, other, Text, {.value = "WA", .size = 20,
        .font = ecs_lookup(world, "box.text.DefaultFont")});
    ecs_log_set_level(-4);
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    const FontStatus *status = ecs_get(world, font, FontStatus);
    test_int(status->state, LoadFailed);
    test_assert(status->error != NULL);
    test_assert(strstr(status->error, "units per em") != NULL);
    test_flt(ecs_get(world, e, TextBounds)->width, 0);
    test_assert(ecs_get(world, other, TextBounds)->width > 0);

    ecs_os_free(path);
    ecs_os_free(data);
    ecs_os_free(src);
    ecs_fini(world);
}

/** Write bytes into a file and give it a modification time, so its stamp differs for sure
 * from the stamp of any earlier content.
 *
 * @param path The file
 * @param data The bytes
 * @param size Number of bytes
 * @param mtime Seconds of the modification time
 */
static void text_write_file(
    const char *path,
    const uint8_t *data,
    long size,
    int64_t mtime)
{
    FILE *f = fopen(path, "wb");
    test_assert(f != NULL);
    test_int((long)fwrite(data, 1, (size_t)size, f), size);
    fclose(f);
    struct timespec times[2] = {{ .tv_sec = (time_t)mtime }, { .tv_sec = (time_t)mtime }};
    test_int(utimensat(AT_FDCWD, path, times, 0), 0);
}


/** Run frames until a font is no longer loading.
 *
 * @param world The world
 * @param font The font entity
 * @return The status
 */
static const FontStatus* text_wait_font(
    ecs_world_t *world,
    ecs_entity_t font)
{
    int32_t frames = 0;
    ecs_progress(world, 0);
    while (ecs_get(world, font, FontStatus)->state == LoadPending && frames < 100) {
        ecs_progress(world, 0);
        frames ++;
    }

    ecs_progress(world, 0);

    return ecs_get(world, font, FontStatus);
}

void Text_font_file_change_reloads(void) {
    // engine/file_watch
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, FileWatch, {.interval = 0});

    char *src = box_file_locate("test/assets/fonts/B612-Regular.ttf");
    test_assert(src != NULL);
    FILE *f = fopen(src, "rb");
    test_assert(f != NULL);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *data = ecs_os_malloc((ecs_size_t)size);
    test_int((long)fread(data, 1, (size_t)size, f), size);
    fclose(f);

    char *path = flecs_asprintf("%s/watched.ttf", ecs_singleton_get(world, AppStatus)->tmp_dir);
    text_write_file(path, data, size, 1000000000);

    ecs_entity_t font = ecs_new(world);
    ecs_set(world, font, Font, {.path = path});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Text, {.value = "WA", .size = 20, .font = font});
    const FontStatus *status = text_wait_font(world, font);
    test_int(status->state, LoadReady);
    test_int(status->revision, 1);
    float w = ecs_get(world, e, TextBounds)->width;
    test_assert(w > 0);
    test_int(ecs_singleton_get(world, FileWatchStatus)->files, 1);

    uint32_t head = 0;
    int32_t i, tables = (data[4] << 8) | data[5];
    for (i = 0; i < tables; i ++) {
        const uint8_t *rec = data + 12 + i * 16;
        if (!memcmp(rec, "head", 4)) {
            head = ((uint32_t)rec[8] << 24) | (rec[9] << 16) | (rec[10] << 8) | rec[11];
        }
    }

    test_assert(head != 0);
    uint32_t units = ((uint32_t)data[head + 18] << 8) | data[head + 19];
    test_assert(units > 0);
    units *= 2;
    data[head + 18] = (uint8_t)(units >> 8);
    data[head + 19] = (uint8_t)(units & 0xff);
    text_write_file(path, data, size, 1000000100);

    status = text_wait_font(world, font);
    test_int(status->state, LoadReady);
    test_int(status->revision, 2);
    test_assert(status->error == NULL);
    float reloaded = ecs_get(world, e, TextBounds)->width;
    test_assert(reloaded > 0);
    test_assert(fabsf(reloaded - w) > 1);
    test_assert(reloaded < w);
    float h = ecs_get(world, e, TextBounds)->height;

    ecs_log_set_level(-4);
    text_write_file(path, data, 10, 1000000200);
    status = text_wait_font(world, font);
    test_int(status->state, LoadFailed);
    test_int(status->revision, 2);
    test_assert(status->error != NULL);
    test_flt(ecs_get(world, e, TextBounds)->width, reloaded);
    test_flt(ecs_get(world, e, TextBounds)->height, h);
    test_int(ecs_singleton_get(world, FileWatchStatus)->files, 1);
    test_int(ecs_singleton_get(world, FileWatchStatus)->changes, 2);

    ecs_os_free(path);
    ecs_os_free(data);
    ecs_os_free(src);
    ecs_fini(world);
}

void Text_font_tables_outside_file(void) {
    // hardening/glyph_recursion
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char *src = box_file_locate("test/assets/fonts/B612-Regular.ttf");
    test_assert(src != NULL);
    FILE *f = fopen(src, "rb");
    test_assert(f != NULL);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *orig = ecs_os_malloc((ecs_size_t)size);
    uint8_t *data = ecs_os_malloc((ecs_size_t)size);
    test_int((long)fread(orig, 1, (size_t)size, f), size);
    fclose(f);

    uint32_t loca = 0, loca_rec = 0, last_rec = 0, last_off = 0;
    int32_t i, v, tables = (orig[4] << 8) | orig[5];
    for (i = 0; i < tables; i ++) {
        const uint8_t *rec = orig + 12 + i * 16;
        uint32_t off = ((uint32_t)rec[8] << 24) | (rec[9] << 16) | (rec[10] << 8) | rec[11];
        if (!memcmp(rec, "loca", 4)) {
            loca = off;
            loca_rec = 12 + (uint32_t)i * 16;
        }

        if (off >= last_off) {
            last_off = off;
            last_rec = 12 + (uint32_t)i * 16;
        }
    }

    test_assert(loca && loca_rec && last_rec);
    const char *expect[] = { "loca", "loca", "outside the file", "outside the file" };
    ecs_entity_t fonts[4], texts[4];
    for (v = 0; v < 4; v ++) {
        long len = size;
        ecs_os_memcpy(data, orig, (ecs_size_t)size);
        if (v == 0) {
            data[loca_rec + 12] = 0;
            data[loca_rec + 13] = 0;
            data[loca_rec + 14] = 0;
            data[loca_rec + 15] = 100;
        } else if (v == 1) {
            data[loca + 2 * 56] = 0xff;
            data[loca + 2 * 56 + 1] = 0xff;
        } else if (v == 2) {
            data[last_rec + 14] = 0x10;
        } else {
            len = 10;
        }

        char *path = flecs_asprintf("%s/tables_%d.ttf",
            ecs_singleton_get(world, AppStatus)->tmp_dir, v);
        f = fopen(path, "wb");
        test_assert(f != NULL);
        test_int((long)fwrite(data, 1, (size_t)len, f), len);
        fclose(f);
        fonts[v] = ecs_new(world);
        ecs_set(world, fonts[v], Font, {.path = path});
        texts[v] = ecs_new(world);
        ecs_set(world, texts[v], Text, {.value = "WA", .size = 20, .font = fonts[v]});
        ecs_os_free(path);
    }

    ecs_entity_t other = ecs_new(world);
    ecs_set(world, other, Text, {.value = "WA", .size = 20,
        .font = ecs_lookup(world, "box.text.DefaultFont")});
    ecs_log_set_level(-4);
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    for (v = 0; v < 4; v ++) {
        const FontStatus *status = ecs_get(world, fonts[v], FontStatus);
        test_int(status->state, LoadFailed);
        test_assert(status->error != NULL);
        test_assert(v == 3 || strstr(status->error, expect[v]) != NULL);
        test_flt(ecs_get(world, texts[v], TextBounds)->width, 0);
    }

    test_assert(ecs_get(world, other, TextBounds)->width > 0);

    ecs_os_free(data);
    ecs_os_free(orig);
    ecs_os_free(src);
    ecs_fini(world);
}

void Text_utf8_replaced(void) {
    // ui_fixes/utf8
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t font = ecs_lookup(world, "box.text.DefaultFont");

    /* Every value of a group measures as wide as the first value of the group: invalid bytes,
     * overlong forms, surrogates and code points above U+10FFFF become one U+FFFD each, the
     * boundaries of each sequence length decode, and a sequence cut off at the end of the value
     * becomes one U+FFFD */
    const char *groups[][12] = {
        { "a\xEF\xBF\xBD" "b", "a\xE9" "b", "a\x80" "b", "a\xBF" "b", "a\xC0" "b",
            "a\xC1" "b", "a\xF5" "b", "a\xFF" "b", "a\xE2\x82" "b", "a\xF0\x9F\x98" "b" },
        { "\xEF\xBF\xBD\xEF\xBF\xBD", "\xC0\xAF", "\xC1\xBF" },
        { "\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD", "\xE0\x80\xAF", "\xE0\x9F\xBF",
            "\xED\xA0\x80", "\xED\xAF\xBF", "\xED\xB0\x80", "\xED\xBF\xBF" },
        { "\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD", "\xF0\x80\x80\xAF",
            "\xF0\x8F\xBF\xBF", "\xF4\x90\x80\x80", "\xF4\xBF\xBF\xBF", "\xF5\x80\x80\x80",
            "\xF7\xBF\xBF\xBF" },
        { "\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD",
            "\xED\xA0\xBD\xED\xB8\x80" },
        { "a\xC2\x80" "b", "a\xDF\xBF" "b", "a\xE0\xA0\x80" "b", "a\xED\x9F\xBF" "b",
            "a\xEF\xBF\xBF" "b", "a\xF0\x90\x80\x80" "b", "a\xF4\x8F\xBF\xBF" "b" },
        { "a\xEF\xBF\xBD", "a\xF0\x9F\x98", "a\xE2\x82", "a\xE2", "a\xC3" },
        { "\xEF\xBF\xBD", "\xE2", "\xF4\x8F", "\xC3" }
    };

    /* Values the groups are compared with: "ab", "/", two U+FFFD between a and b, é in UTF-8
     * and in Latin-1, an em dash, an ellipsis and a hyphen */
    const char *others[] = { "ab", "/", "a\xEF\xBF\xBD\xEF\xBF\xBD" "b", "\xC3\xA9", "\xE9",
        "\xE2\x80\x94", "\xE2\x80\xA6", "-" };
    ecs_entity_t texts[8][12] = {{0}}, other[8];
    float group[8], w[8];
    int32_t g, i;
    for (g = 0; g < 8; g ++) {
        for (i = 0; i < 12 && groups[g][i]; i ++) {
            texts[g][i] = ecs_new(world);
            ecs_set(world, texts[g][i], Text, {.value = ECS_CONST_CAST(char*, groups[g][i]),
                .size = 20, .font = font});
        }

        other[g] = ecs_new(world);
        ecs_set(world, other[g], Text, {.value = ECS_CONST_CAST(char*, others[g]), .size = 20,
            .font = font});
    }

    ecs_progress(world, 0);

    for (g = 0; g < 8; g ++) {
        group[g] = ecs_get(world, texts[g][0], TextBounds)->width;
        w[g] = ecs_get(world, other[g], TextBounds)->width;
        for (i = 1; i < 12 && texts[g][i]; i ++) {
            test_flt(ecs_get(world, texts[g][i], TextBounds)->width, group[g]);
        }
    }

    test_assert(group[0] > w[0]);
    test_assert(group[1] > w[1]);
    test_assert(fabsf(group[5] - w[2]) > 1);
    test_assert(w[3] > 0);
    test_assert(fabsf(w[3] - w[4]) > 0.01f);
    test_assert(w[5] > 0);
    test_assert(w[6] > 0);
    test_assert(fabsf(w[5] - group[7]) > 0.5f);
    test_assert(fabsf(w[6] - group[7]) > 0.5f);
    test_assert(w[5] > w[7]);
    test_assert(group[7] > 0);

    ecs_fini(world);
}

/** Count the atlas textures a packet destroys, without rendering it.
 *
 * @param ctx Counter of destroyed textures
 * @param packet The packet
 */
static void text_field_count_destroyed(
    void *ctx,
    const box_render_packet_t *packet)
{
    int32_t i, *count = ctx;
    for (i = 0; i < ecs_vec_count(&packet->resources); i ++) {
        const box_render_resource_t *r = ecs_vec_get_t(
            &packet->resources, box_render_resource_t, i);
        *count += r->kind == BOX_RENDER_TEXTURE && r->op == BOX_RENDER_DESTROY;
    }
}

void Text_budget_releases_idle_pages(void) {
    // ui_fixes/atlas_upload
    ecs_os_init();
    char *src = box_file_locate("test/assets/fonts/B612-Regular.ttf");
    test_assert(src != NULL);
    FILE *f = fopen(src, "rb");
    test_assert(f != NULL);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *data = malloc((size_t)size);
    test_int((long)fread(data, 1, (size_t)size, f), size);
    fclose(f);
    int32_t t, tables = (data[4] << 8) | data[5];
    for (t = 0; t < tables; t ++) {
        const uint8_t *rec = data + 12 + t * 16;
        uint32_t off = ((uint32_t)rec[8] << 24) | (rec[9] << 16) | (rec[10] << 8) | rec[11];
        if (!memcmp(rec, "head", 4)) {
            data[off + 18] = 250 >> 8;
            data[off + 19] = 250 & 0xff;
        }
    }

    ecs_os_free(src);
    int32_t destroyed = 0, k, i, run;
    for (run = 0; run < 1; run ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);
        char *path = flecs_asprintf("%s/big_glyphs.ttf",
            ecs_singleton_get(world, AppStatus)->tmp_dir);
        f = fopen(path, "wb");
        test_assert(f != NULL);
        test_int((long)fwrite(data, 1, (size_t)size, f), size);
        fclose(f);
        box_render_backend_t backend = {
            .render = text_field_count_destroyed, .ctx = &destroyed };
        box_render_set_backend(world, &backend);
        ecs_strbuf_t buf = ECS_STRBUF_INIT;
        for (k = 0x21; k < 0x21 + 60; k ++) {
            ecs_strbuf_appendch(&buf, (char)k);
        }

        char *value = ecs_strbuf_get(&buf);
        ecs_entity_t font = ecs_new(world);
        ecs_set(world, font, Font, {.path = path, .atlas_pages = 0});
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Text, {.value = value, .size = 3, .font = font});
        for (i = 0; i < 3; i ++) {
            ecs_progress(world, 0);
        }

        test_int(ecs_get(world, font, FontStatus)->state, LoadReady);
        int32_t revision = ecs_get(world, font, FontStatus)->revision;
        test_int(destroyed, 0);

        ecs_set(world, font, Font, {.path = path, .atlas_pages = 1});
        for (i = 0; i < 3; i ++) {
            ecs_progress(world, 0);
        }

        test_int(ecs_get(world, font, FontStatus)->revision, revision);
        test_int(destroyed, 0);

        ecs_set(world, e, Text, {.value = "", .size = 3, .font = font});
        for (i = 0; i < 3; i ++) {
            ecs_progress(world, 0);
        }

        test_assert(destroyed >= 2);
        int32_t kept = destroyed;
        ecs_set(world, font, Font, {.path = path, .atlas_pages = 0});
        for (i = 0; i < 3; i ++) {
            ecs_progress(world, 0);
        }

        test_int(destroyed, kept + 1);
        test_int(ecs_get(world, font, FontStatus)->revision, revision);
        ecs_os_free(value);
        ecs_os_free(path);
        ecs_fini(world);
    }

    free(data);
    ecs_os_fini();
}

void Text_budget_keeps_pages_of_copied_glyphs(void) {
    // ui_fixes/atlas_upload
    ecs_os_init();
    char *src = box_file_locate("test/assets/fonts/B612-Regular.ttf");
    test_assert(src != NULL);
    FILE *f = fopen(src, "rb");
    test_assert(f != NULL);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *data = malloc((size_t)size);
    test_int((long)fread(data, 1, (size_t)size, f), size);
    fclose(f);
    int32_t t, tables = (data[4] << 8) | data[5];
    for (t = 0; t < tables; t ++) {
        const uint8_t *rec = data + 12 + t * 16;
        uint32_t off = ((uint32_t)rec[8] << 24) | (rec[9] << 16) | (rec[10] << 8) | rec[11];
        if (!memcmp(rec, "head", 4)) {
            data[off + 18] = 250 >> 8;
            data[off + 19] = 250 & 0xff;
        }
    }

    ecs_os_free(src);
    int32_t destroyed = 0, k, i;
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    char *path = flecs_asprintf("%s/big_glyphs.ttf",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    f = fopen(path, "wb");
    test_assert(f != NULL);
    test_int((long)fwrite(data, 1, (size_t)size, f), size);
    fclose(f);
    box_render_backend_t backend = {
        .render = text_field_count_destroyed, .ctx = &destroyed };
    box_render_set_backend(world, &backend);
    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    for (k = 0x21; k < 0x21 + 60; k ++) {
        ecs_strbuf_appendch(&buf, (char)k);
    }

    char *value = ecs_strbuf_get(&buf);
    ecs_entity_t font = ecs_new(world);
    ecs_set(world, font, Font, {.path = path, .atlas_pages = 0});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Text, {.value = value, .size = 3, .font = font});
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
    }

    test_int(ecs_get(world, font, FontStatus)->state, LoadReady);
    test_assert(ecs_vec_count(&ecs_get(world, e, TextGlyphs)->glyphs) > 0);
    ecs_entity_t copy = ecs_new(world);
    ecs_set_ptr(world, copy, TextGlyphs, ecs_get(world, e, TextGlyphs));
    ecs_set(world, font, Font, {.path = path, .atlas_pages = 1});
    ecs_set(world, e, Text, {.value = "", .size = 3, .font = font});
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
    }

    test_int(destroyed, 0);

    ecs_entity_t moved = ecs_new(world);
    ecs_add_id(world, moved, ecs_new(world));
    ecs_set_ptr(world, moved, TextGlyphs, ecs_get(world, copy, TextGlyphs));
    ecs_delete(world, copy);
    ecs_add_id(world, moved, ecs_new(world));
    ecs_set(world, e, Text, {.value = "", .size = 3, .font = font});
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
    }

    test_int(destroyed, 0);

    ecs_delete(world, moved);
    ecs_set(world, e, Text, {.value = "", .size = 3, .font = font});
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
    }

    test_assert(destroyed >= 2);
    ecs_os_free(value);
    ecs_os_free(path);
    ecs_fini(world);
    free(data);
    ecs_os_fini();
}

/** Replace the TextSpans of an entity.
 *
 * @param world The world
 * @param e The entity
 * @param spans The spans
 * @param count Number of spans
 */
static void spans_set(
    ecs_world_t *world,
    ecs_entity_t e,
    const TextSpan *spans,
    int32_t count)
{
    TextSpans *ts = ecs_ensure(world, e, TextSpans);
    int32_t i;
    ecs_vec_clear(&ts->spans);
    for (i = 0; i < count; i ++) {
        *ecs_vec_append_t(NULL, &ts->spans, TextSpan) = spans[i];
    }

    ecs_modified(world, e, TextSpans);
}

void Text_span_batches(void) {
    // ui/text_spans
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 10});
    ecs_set(world, camera, Camera, {.ortho = true, .ortho_scale = 1, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 128, .height = 64, .resolution_scale = 1});
    ecs_entity_t styled = ecs_entity(world, { .name = "styled_font" });
    ecs_set(world, styled, Font, { .path = "test/assets/fonts/B612-Regular.ttf",
        .atlas_pages = 4 });
    ecs_entity_t bold = ecs_entity(world, { .name = "bold_font" });
    ecs_set(world, bold, Font, { .path = "test/assets/fonts/B612-Bold.ttf", .atlas_pages = 4 });
    ecs_entity_t variants = ecs_entity(world, { .name = "variant_font" });
    ecs_set(world, variants, Font, { .path = "test/assets/fonts/B612-Regular.ttf",
        .atlas_pages = 4 });
    ecs_set(world, variants, FontVariants, { .bold = bold });
    box_render_draws_stats_t plain = {0}, spans = {0}, again = {0};
    int32_t i;

    /* Colored spans draw in the batches of the plain text */
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, Rgb, {255, 255, 255});
    ecs_set(world, e, Text, {.value = "II II", .size = 60, .line_height = 75,
        .font = ecs_lookup(world, "box.text.DefaultFont")});
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
    }

    box_render_draws_stats(world, &plain);
    test_int(plain.instances, 4);
    spans_set(world, e, (TextSpan[]){
        { 0, 1, { 255, 0, 0, 255 } },
        { 1, 2, { 0, 255, 0, 255 } },
        { 3, 4, { 0, 0, 255, 255 } }
    }, 3);
    ecs_progress(world, 0);
    box_render_draws_stats(world, &spans);
    test_int(spans.batches, plain.batches);
    test_int(spans.instances, plain.instances);
    test_int(spans.dynamic, plain.dynamic);
    spans_set(world, e, (TextSpan[]){{ 0, 2, { 255, 0, 0, 100 } }}, 1);
    ecs_progress(world, 0);
    box_render_draws_stats(world, &spans);
    test_int(spans.batches, plain.batches);
    test_int(spans.instances, plain.instances);

    /* Synthesized bold and italic draw in the batches of the plain text */
    ecs_set(world, e, Text, {.value = "II II", .size = 60, .line_height = 75, .font = styled});
    spans_set(world, e, NULL, 0);
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
    }

    box_render_draws_stats(world, &plain);
    test_int(plain.instances, 4);
    spans_set(world, e, (TextSpan[]){
        { 0, 1, {0}, .bold = true, .keep_color = true },
        { 1, 2, {0}, .italic = true, .keep_color = true },
        { 3, 5, { 255, 0, 0, 255 }, .bold = true, .italic = true }
    }, 3);
    ecs_progress(world, 0);
    box_render_draws_stats(world, &spans);
    test_int(spans.batches, plain.batches);
    test_int(spans.instances, plain.instances);
    test_int(spans.dynamic, plain.dynamic);

    /* The bold face draws from its own page: one batch more for the line, and more glyphs of
     * the faces on the same pages add no batch */
    ecs_set(world, e, Text, {.value = "II II", .size = 60, .line_height = 75,
        .font = variants});
    spans_set(world, e, NULL, 0);
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
    }

    box_render_draws_stats(world, &plain);
    test_int(plain.instances, 4);
    spans_set(world, e, (TextSpan[]){
        { 0, 1, {0}, .bold = true, .keep_color = true },
        { 3, 5, { 255, 0, 0, 255 }, .bold = true }
    }, 2);
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
    }

    box_render_draws_stats(world, &spans);
    test_int(spans.instances, plain.instances);
    test_int(spans.batches, plain.batches + 1);
    spans_set(world, e, (TextSpan[]){
        { 0, 2, {0}, .bold = true, .keep_color = true },
        { 4, 5, {0}, .bold = true, .italic = true, .keep_color = true }
    }, 2);
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
    }

    box_render_draws_stats(world, &again);
    test_int(again.instances, plain.instances);
    test_int(again.batches, spans.batches);

    ecs_fini(world);
}
