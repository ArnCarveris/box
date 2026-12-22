/**
 * @file TextureGraphFiles.c
 * @brief Tests for TextureGraphFiles on the GPU backend: the images of the graphs of a script
 * are written next to it, a later load reads them without evaluating a graph and gets the same
 * texels, within the precision of .hdr for GraphHdr, a change of the script removes them, and
 * graphs that depend on time or worlds without the setting write nothing.
 */

#include <box.h>
#include <bake_test.h>

#ifdef _WIN32
/** Why the cases are skipped on Windows: they walk folders with dirent under /tmp */
#define TGF_POSIX_ONLY ("15 Dec 2026, dirent and /tmp paths only")

void TextureGraphFiles_writes_images(void)
{
    test_quarantine(TGF_POSIX_ONLY);
}

void TextureGraphFiles_reads_images(void)
{
    test_quarantine(TGF_POSIX_ONLY);
}

void TextureGraphFiles_script_change_removes_images(void)
{
    test_quarantine(TGF_POSIX_ONLY);
}

void TextureGraphFiles_disabled_writes_nothing(void)
{
    test_quarantine(TGF_POSIX_ONLY);
}

void TextureGraphFiles_animated_not_written(void)
{
    test_quarantine(TGF_POSIX_ONLY);
}

void TextureGraphFiles_preview_evaluates_read_image(void)
{
    test_quarantine(TGF_POSIX_ONLY);
}

void TextureGraphFiles_graph_edit_keeps_other_images(void)
{
    test_quarantine(TGF_POSIX_ONLY);
}

void TextureGraphFiles_unrelated_edit_keeps_images(void)
{
    test_quarantine(TGF_POSIX_ONLY);
}
#else
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "render.h"
#include "texture.h"

/** Frames a test waits at most for the images and their files */
#define TGF_FRAMES (600)

/** Textures of files.flecs */
static const char *tgf_textures[] = {
    "files.color", "files.color_copy", "files.linear", "files.single", "files.hdr",
    "files.float", "files.float4"
};

/** Number of textures of files.flecs */
#define TGF_TEXTURES (7)

/** Image files of files.flecs: color and color_copy share one */
#define TGF_IMAGES (6)

void TextureGraphFiles_writes_images(void)
{
    char dir[] = "/tmp/box_tgf_XXXXXX", script[256], cache[256], hash[256], parent[256];
    test_assert(mkdtemp(dir) != NULL);
    snprintf(script, sizeof(script), "%s/files.flecs", dir);
    snprintf(parent, sizeof(parent), "%s/texture_cache", dir);
    snprintf(cache, sizeof(cache), "%s/files", parent);
    snprintf(hash, sizeof(hash), "%s/hash", cache);

    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_singleton_set(world, TextureGraphFiles, {.enabled = true});
    ecs_set(world, ecs_new(world), Surface, {.width = 16, .height = 16, .resolution_scale = 1});

    char *asset = box_app_locate("test/assets/textures/graph/files.flecs");
    FILE *in = fopen(asset, "rb");
    FILE *out = fopen(script, "wb");
    char buf[4096];
    test_assert(in != NULL && out != NULL);
    size_t n = fread(buf, 1, sizeof(buf), in);
    fwrite(buf, 1, n, out);
    fclose(in);
    fclose(out);
    ecs_os_free(asset);
    test_assert(ecs_script(world, {.entity = ecs_new(world), .filename = script}) != 0);

    int32_t i, f, images = 0;
    for (f = 0; f < TGF_FRAMES && images < TGF_IMAGES; f ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
        images = 0;
        DIR *d = opendir(cache);
        struct dirent *entry;
        while (d && (entry = readdir(d))) {
            images += !strstr(entry->d_name, ".tmp") && (strstr(entry->d_name, ".png") ||
                    strstr(entry->d_name, ".hdr") || strstr(entry->d_name, ".tex"));
        }

        if (d) {
            closedir(d);
        }
    }

    for (f = 0; f < 10; f ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
    }

    test_int(images, TGF_IMAGES);
    for (i = 0; i < TGF_TEXTURES; i ++) {
        const TextureStatus *s = ecs_get(world, ecs_lookup(world, tgf_textures[i]),
            TextureStatus);
        test_assert(s != NULL);
        test_int(s->state, LoadReady);
    }

    const TextureGraphStats *stats = ecs_singleton_get(world, TextureGraphStats);
    test_assert(stats != NULL);
    test_assert(stats->evaluations > 0);
    test_assert(access(hash, F_OK) == 0);
    ecs_fini(world);

    int32_t png = 0, hdr = 0, raw = 0;
    DIR *types = opendir(cache);
    struct dirent *type;
    while ((type = readdir(types))) {
        png += strstr(type->d_name, ".png") != NULL;
        hdr += strstr(type->d_name, ".hdr") != NULL;
        raw += strstr(type->d_name, ".tex") != NULL;
    }

    closedir(types);
    test_int(png, 3);
    test_int(hdr, 1);
    test_int(raw, 2);

    DIR *d = opendir(cache);
    struct dirent *entry;
    while ((entry = readdir(d))) {
        char file[512];
        snprintf(file, sizeof(file), "%s/%s", cache, entry->d_name);
        if (entry->d_name[0] != '.') {
            remove(file);
        }
    }

    closedir(d);
    rmdir(cache);
    rmdir(parent);
    remove(script);
    rmdir(dir);
}

void TextureGraphFiles_reads_images(void)
{
    char dir[] = "/tmp/box_tgf_XXXXXX", script[256], cache[256], parent[256];
    test_assert(mkdtemp(dir) != NULL);
    snprintf(script, sizeof(script), "%s/files.flecs", dir);
    snprintf(parent, sizeof(parent), "%s/texture_cache", dir);
    snprintf(cache, sizeof(cache), "%s/files", parent);

    void *texels[TGF_TEXTURES] = {0};
    box_texture_copy_t copies[TGF_TEXTURES] = {0};
    int32_t pass, i, f;
    for (pass = 0; pass < 2; pass ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);
        ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
        ecs_singleton_set(world, TextureGraphFiles, {.enabled = true});
        ecs_set(world, ecs_new(world), Surface, {
            .width = 16, .height = 16, .resolution_scale = 1});
        if (pass == 0) {
            char *asset = box_app_locate("test/assets/textures/graph/files.flecs");
            FILE *in = fopen(asset, "rb");
            FILE *out = fopen(script, "wb");
            char buf[4096];
            test_assert(in != NULL && out != NULL);
            size_t n = fread(buf, 1, sizeof(buf), in);
            fwrite(buf, 1, n, out);
            fclose(in);
            fclose(out);
            ecs_os_free(asset);
        }

        test_assert(ecs_script(world, {.entity = ecs_new(world), .filename = script}) != 0);
        for (i = 0; i < TGF_TEXTURES; i ++) {
            ecs_add(world, ecs_lookup(world, tgf_textures[i]), TextureReadback);
        }

        int32_t ready = 0, images = 0;
        for (f = 0; f < TGF_FRAMES && (ready < TGF_TEXTURES || images < TGF_IMAGES); f ++) {
            ecs_progress(world, 1.0f / 60);
            box_render_sync(world);
            ready = 0;
            for (i = 0; i < TGF_TEXTURES; i ++) {
                const TextureReadbackStatus *s = ecs_get(world,
                    ecs_lookup(world, tgf_textures[i]), TextureReadbackStatus);
                ready += s && s->ready;
            }

            images = 0;
            DIR *d = opendir(cache);
            struct dirent *entry;
            while (d && (entry = readdir(d))) {
                images += !strstr(entry->d_name, ".tmp") && (strstr(entry->d_name, ".png") ||
                    strstr(entry->d_name, ".hdr") || strstr(entry->d_name, ".tex"));
            }

            if (d) {
                closedir(d);
            }
        }

        for (f = 0; f < 10; f ++) {
            ecs_progress(world, 1.0f / 60);
            box_render_sync(world);
        }

        test_int(ready, TGF_TEXTURES);
        test_int(images, TGF_IMAGES);
        const TextureGraphStats *stats = ecs_singleton_get(world, TextureGraphStats);
        test_assert(stats != NULL);
        if (pass == 0) {
            test_assert(stats->evaluations > 0);
        } else {
            test_int(stats->evaluations, 0);
            test_int(stats->programs, 0);
        }

        for (i = 0; i < TGF_TEXTURES; i ++) {
            box_texture_copy_t copy;
            test_bool(box_texture_readback(world, ecs_lookup(world, tgf_textures[i]), &copy),
                true);
            int32_t size = copy.width * copy.height * box_texture_copy_texel_size(copy.format);
            if (pass == 0) {
                copies[i] = copy;
                texels[i] = malloc((size_t)size);
                memcpy(texels[i], copy.data, (size_t)size);
                continue;
            }

            test_int(copy.width, copies[i].width);
            test_int(copy.height, copies[i].height);
            test_int(copy.format, copies[i].format);
            if (copy.format != ReadbackRGBA16Float) {
                test_assert(!memcmp(copy.data, texels[i], (size_t)size));
                continue;
            }

            const uint16_t *want = texels[i], *have = copy.data;
            int32_t t, c;
            for (t = 0; t < copy.width * copy.height; t ++) {
                float rgb[3], largest = 0;
                for (c = 0; c < 3; c ++) {
                    rgb[c] = box_half_to_float(want[t * 4 + c]);
                    rgb[c] = rgb[c] < 0 ? 0 : rgb[c];
                    largest = rgb[c] > largest ? rgb[c] : largest;
                }

                for (c = 0; c < 3; c ++) {
                    float got = box_half_to_float(have[t * 4 + c]);
                    test_assert(fabsf(got - rgb[c]) <= largest / 64 + 0.001f);
                }

                test_flt(box_half_to_float(have[t * 4 + 3]), 1.0f);
            }
        }

        ecs_fini(world);
    }

    for (i = 0; i < TGF_TEXTURES; i ++) {
        free(texels[i]);
    }

    DIR *d = opendir(cache);
    struct dirent *entry;
    while ((entry = readdir(d))) {
        char file[512];
        snprintf(file, sizeof(file), "%s/%s", cache, entry->d_name);
        if (entry->d_name[0] != '.') {
            remove(file);
        }
    }

    closedir(d);
    rmdir(cache);
    rmdir(parent);
    remove(script);
    rmdir(dir);
}

void TextureGraphFiles_script_change_removes_images(void)
{
    char dir[] = "/tmp/box_tgf_XXXXXX", script[256], cache[256], parent[256];
    test_assert(mkdtemp(dir) != NULL);
    snprintf(script, sizeof(script), "%s/files.flecs", dir);
    snprintf(parent, sizeof(parent), "%s/texture_cache", dir);
    snprintf(cache, sizeof(cache), "%s/files", parent);

    char first[TGF_IMAGES][64];
    int32_t pass, f, i, images = 0;
    for (pass = 0; pass < 2; pass ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);
        ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
        ecs_singleton_set(world, TextureGraphFiles, {.enabled = true});
        ecs_set(world, ecs_new(world), Surface, {
            .width = 16, .height = 16, .resolution_scale = 1});

        char *asset = box_app_locate("test/assets/textures/graph/files.flecs");
        FILE *in = fopen(asset, "rb");
        FILE *out = fopen(script, "wb");
        char buf[4096];
        test_assert(in != NULL && out != NULL);
        size_t n = fread(buf, 1, sizeof(buf) - 1, in);
        buf[n] = '\0';
        char *seed = strstr(buf, "seed: 11");
        test_assert(seed != NULL);
        if (pass == 1) {
            seed[7] = '2';
        }

        fwrite(buf, 1, n, out);
        fclose(in);
        fclose(out);
        ecs_os_free(asset);
        test_assert(ecs_script(world, {.entity = ecs_new(world), .filename = script}) != 0);

        int32_t stale = 0;
        for (f = 0; f < TGF_FRAMES && (images < TGF_IMAGES || stale); f ++) {
            ecs_progress(world, 1.0f / 60);
            box_render_sync(world);
            images = 0;
            stale = 0;
            DIR *d = opendir(cache);
            struct dirent *entry;
            while (d && (entry = readdir(d))) {
                if (strstr(entry->d_name, ".tmp") || !(strstr(entry->d_name, ".png") ||
                    strstr(entry->d_name, ".hdr") || strstr(entry->d_name, ".tex")))
                {
                    continue;
                }

                for (i = 0; pass == 1 && i < TGF_IMAGES; i ++) {
                    stale += !strcmp(entry->d_name, first[i]);
                }

                if (pass == 0 && images < TGF_IMAGES) {
                    snprintf(first[images], sizeof(first[images]), "%s", entry->d_name);
                }

                images ++;
            }

            if (d) {
                closedir(d);
            }
        }

        for (f = 0; f < 10; f ++) {
            ecs_progress(world, 1.0f / 60);
            box_render_sync(world);
        }

        test_int(images, TGF_IMAGES);
        test_int(stale, 0);
        const TextureGraphStats *stats = ecs_singleton_get(world, TextureGraphStats);
        test_assert(stats != NULL);
        test_assert(stats->evaluations > 0);
        ecs_fini(world);
    }

    DIR *d = opendir(cache);
    struct dirent *entry;
    while ((entry = readdir(d))) {
        char file[512];
        snprintf(file, sizeof(file), "%s/%s", cache, entry->d_name);
        if (entry->d_name[0] != '.') {
            remove(file);
        }
    }

    closedir(d);
    rmdir(cache);
    rmdir(parent);
    remove(script);
    rmdir(dir);
}

void TextureGraphFiles_unrelated_edit_keeps_images(void)
{
    char dir[] = "/tmp/box_tgf_XXXXXX", script[256], cache[256], parent[256];
    test_assert(mkdtemp(dir) != NULL);
    snprintf(script, sizeof(script), "%s/files.flecs", dir);
    snprintf(parent, sizeof(parent), "%s/texture_cache", dir);
    snprintf(cache, sizeof(cache), "%s/files", parent);

    char first[TGF_IMAGES][64];
    int32_t pass, f, i, images = 0, kept = 0, stale = 0, evaluations = 0;
    for (pass = 0; pass < 2; pass ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);
        ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
        ecs_singleton_set(world, TextureGraphFiles, {.enabled = true});
        ecs_set(world, ecs_new(world), Surface, {
            .width = 16, .height = 16, .resolution_scale = 1});

        char *asset = box_app_locate("test/assets/textures/graph/files.flecs");
        FILE *in = fopen(asset, "rb");
        FILE *out = fopen(script, "wb");
        char buf[4096];
        test_assert(in != NULL && out != NULL);
        size_t n = fread(buf, 1, sizeof(buf) - 64, in);
        buf[n] = '\0';
        if (pass == 1) {
            strcat(buf, "\nunrelated {}\n");
        }

        fwrite(buf, 1, strlen(buf), out);
        fclose(in);
        fclose(out);
        ecs_os_free(asset);
        test_assert(ecs_script(world, {.entity = ecs_new(world), .filename = script}) != 0);

        for (f = 0; f < TGF_FRAMES; f ++) {
            ecs_progress(world, 1.0f / 60);
            box_render_sync(world);
            images = 0;
            kept = 0;
            stale = 0;
            DIR *d = opendir(cache);
            struct dirent *entry;
            while (d && (entry = readdir(d))) {
                if (strstr(entry->d_name, ".tmp") || !(strstr(entry->d_name, ".png") ||
                    strstr(entry->d_name, ".hdr") || strstr(entry->d_name, ".tex")))
                {
                    continue;
                }

                if (pass == 0 && images < TGF_IMAGES) {
                    snprintf(first[images], sizeof(first[images]), "%s", entry->d_name);
                }

                for (i = 0; pass == 1 && i < TGF_IMAGES; i ++) {
                    kept += !strcmp(entry->d_name, first[i]);
                }

                images ++;
            }

            if (d) {
                closedir(d);
            }

            stale = pass == 1 ? TGF_IMAGES - kept : 0;
            if (pass == 0 ? images == TGF_IMAGES : images == TGF_IMAGES && f > 120) {
                break;
            }
        }

        for (f = 0; f < 10; f ++) {
            ecs_progress(world, 1.0f / 60);
            box_render_sync(world);
        }

        const TextureGraphStats *stats = ecs_singleton_get(world, TextureGraphStats);
        test_assert(stats != NULL);
        evaluations = stats->evaluations;
        if (pass == 0) {
            test_assert(evaluations > 0);
        }

        ecs_fini(world);
    }

    test_int(images, TGF_IMAGES);
    test_int(kept, TGF_IMAGES);
    test_int(evaluations, 0);

    DIR *d = opendir(cache);
    struct dirent *entry;
    while ((entry = readdir(d))) {
        char file[512];
        snprintf(file, sizeof(file), "%s/%s", cache, entry->d_name);
        if (entry->d_name[0] != '.') {
            remove(file);
        }
    }

    closedir(d);
    rmdir(cache);
    rmdir(parent);
    remove(script);
    rmdir(dir);
}

void TextureGraphFiles_graph_edit_keeps_other_images(void)
{
    char dir[] = "/tmp/box_tgf_XXXXXX", script[256], cache[256], parent[256];
    test_assert(mkdtemp(dir) != NULL);
    snprintf(script, sizeof(script), "%s/files.flecs", dir);
    snprintf(parent, sizeof(parent), "%s/texture_cache", dir);
    snprintf(cache, sizeof(cache), "%s/files", parent);

    char first[TGF_IMAGES][64];
    int32_t pass, f, i, images = 0, kept = 0, stale = 0, evaluations = 0;
    for (pass = 0; pass < 2; pass ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);
        ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
        ecs_singleton_set(world, TextureGraphFiles, {.enabled = true});
        ecs_set(world, ecs_new(world), Surface, {
            .width = 16, .height = 16, .resolution_scale = 1});

        char *asset = box_app_locate("test/assets/textures/graph/files.flecs");
        FILE *in = fopen(asset, "rb");
        FILE *out = fopen(script, "wb");
        char buf[4096];
        test_assert(in != NULL && out != NULL);
        size_t n = fread(buf, 1, sizeof(buf) - 64, in);
        buf[n] = '\0';
        char *scale = strstr(buf, "scale: 3");
        test_assert(scale != NULL);
        if (pass == 1) {
            scale[7] = '4';
        }

        fwrite(buf, 1, strlen(buf), out);
        fclose(in);
        fclose(out);
        ecs_os_free(asset);
        test_assert(ecs_script(world, {.entity = ecs_new(world), .filename = script}) != 0);

        for (f = 0; f < TGF_FRAMES; f ++) {
            ecs_progress(world, 1.0f / 60);
            box_render_sync(world);
            images = 0;
            kept = 0;
            stale = 0;
            DIR *d = opendir(cache);
            struct dirent *entry;
            while (d && (entry = readdir(d))) {
                if (strstr(entry->d_name, ".tmp") || !(strstr(entry->d_name, ".png") ||
                    strstr(entry->d_name, ".hdr") || strstr(entry->d_name, ".tex")))
                {
                    continue;
                }

                if (pass == 0 && images < TGF_IMAGES) {
                    snprintf(first[images], sizeof(first[images]), "%s", entry->d_name);
                }

                for (i = 0; pass == 1 && i < TGF_IMAGES; i ++) {
                    kept += !strcmp(entry->d_name, first[i]);
                }

                images ++;
            }

            if (d) {
                closedir(d);
            }

            stale = pass == 1 ? TGF_IMAGES - kept : 0;
            if (pass == 0 ? images == TGF_IMAGES : images == TGF_IMAGES && stale == 4) {
                break;
            }
        }

        for (f = 0; f < 10; f ++) {
            ecs_progress(world, 1.0f / 60);
            box_render_sync(world);
        }

        const TextureGraphStats *stats = ecs_singleton_get(world, TextureGraphStats);
        test_assert(stats != NULL);
        evaluations = stats->evaluations;
        if (pass == 0) {
            test_assert(evaluations > 0);
        }

        ecs_fini(world);
    }

    test_int(images, TGF_IMAGES);
    test_int(kept, 2);
    test_int(stale, 4);
    test_assert(evaluations > 0);

    DIR *d = opendir(cache);
    struct dirent *entry;
    while ((entry = readdir(d))) {
        char file[512];
        snprintf(file, sizeof(file), "%s/%s", cache, entry->d_name);
        if (entry->d_name[0] != '.') {
            remove(file);
        }
    }

    closedir(d);
    rmdir(cache);
    rmdir(parent);
    remove(script);
    rmdir(dir);
}

void TextureGraphFiles_disabled_writes_nothing(void)
{
    char dir[] = "/tmp/box_tgf_XXXXXX", script[256], parent[256];
    test_assert(mkdtemp(dir) != NULL);
    snprintf(script, sizeof(script), "%s/files.flecs", dir);
    snprintf(parent, sizeof(parent), "%s/texture_cache", dir);

    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_set(world, ecs_new(world), Surface, {.width = 16, .height = 16, .resolution_scale = 1});

    char *asset = box_app_locate("test/assets/textures/graph/files.flecs");
    FILE *in = fopen(asset, "rb");
    FILE *out = fopen(script, "wb");
    char buf[4096];
    test_assert(in != NULL && out != NULL);
    size_t n = fread(buf, 1, sizeof(buf), in);
    fwrite(buf, 1, n, out);
    fclose(in);
    fclose(out);
    ecs_os_free(asset);
    test_assert(ecs_script(world, {.entity = ecs_new(world), .filename = script}) != 0);

    int32_t i, f, ready = 0;
    for (f = 0; f < TGF_FRAMES && ready < TGF_TEXTURES; f ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
        ready = 0;
        for (i = 0; i < TGF_TEXTURES; i ++) {
            const TextureStatus *s = ecs_get(world, ecs_lookup(world, tgf_textures[i]),
                TextureStatus);
            ready += s && s->state == LoadReady;
        }
    }

    for (f = 0; f < 10; f ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
    }

    test_int(ready, TGF_TEXTURES);
    test_assert(access(parent, F_OK) != 0);
    ecs_fini(world);

    remove(script);
    rmdir(dir);
}

void TextureGraphFiles_animated_not_written(void)
{
    char dir[] = "/tmp/box_tgf_XXXXXX", script[256], parent[256];
    test_assert(mkdtemp(dir) != NULL);
    snprintf(script, sizeof(script), "%s/files_animated.flecs", dir);
    snprintf(parent, sizeof(parent), "%s/texture_cache", dir);

    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_singleton_set(world, TextureGraphFiles, {.enabled = true});
    ecs_set(world, ecs_new(world), Surface, {.width = 16, .height = 16, .resolution_scale = 1});

    char *asset = box_app_locate("test/assets/textures/graph/files_animated.flecs");
    FILE *in = fopen(asset, "rb");
    FILE *out = fopen(script, "wb");
    char buf[4096];
    test_assert(in != NULL && out != NULL);
    size_t n = fread(buf, 1, sizeof(buf), in);
    fwrite(buf, 1, n, out);
    fclose(in);
    fclose(out);
    ecs_os_free(asset);
    test_assert(ecs_script(world, {.entity = ecs_new(world), .filename = script}) != 0);

    ecs_entity_t tex = ecs_lookup(world, "files_animated");
    const TextureStatus *s = NULL;
    int32_t f;
    for (f = 0; f < TGF_FRAMES && !(s && s->state == LoadReady); f ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
        s = ecs_get(world, tex, TextureStatus);
    }

    for (f = 0; f < 10; f ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
    }

    s = ecs_get(world, tex, TextureStatus);
    test_assert(s != NULL);
    test_int(s->state, LoadReady);
    test_assert(access(parent, F_OK) != 0);
    ecs_fini(world);

    remove(script);
    rmdir(dir);
}

void TextureGraphFiles_preview_evaluates_read_image(void)
{
    char dir[] = "/tmp/box_tgf_XXXXXX", script[256], cache[256], parent[256];
    test_assert(mkdtemp(dir) != NULL);
    snprintf(script, sizeof(script), "%s/files.flecs", dir);
    snprintf(parent, sizeof(parent), "%s/texture_cache", dir);
    snprintf(cache, sizeof(cache), "%s/files", parent);

    int32_t pass, i, f;
    for (pass = 0; pass < 2; pass ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);
        ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
        ecs_singleton_set(world, TextureGraphFiles, {.enabled = true});
        ecs_set(world, ecs_new(world), Surface, {
            .width = 16, .height = 16, .resolution_scale = 1});
        if (pass == 0) {
            char *asset = box_app_locate("test/assets/textures/graph/files.flecs");
            FILE *in = fopen(asset, "rb");
            FILE *out = fopen(script, "wb");
            char buf[4096];
            test_assert(in != NULL && out != NULL);
            size_t n = fread(buf, 1, sizeof(buf), in);
            fwrite(buf, 1, n, out);
            fclose(in);
            fclose(out);
            ecs_os_free(asset);
        }

        test_assert(ecs_script(world, {.entity = ecs_new(world), .filename = script}) != 0);

        int32_t ready = 0, images = 0;
        for (f = 0; f < TGF_FRAMES && (ready < TGF_TEXTURES || images < TGF_IMAGES); f ++) {
            ecs_progress(world, 1.0f / 60);
            box_render_sync(world);
            ready = 0;
            for (i = 0; i < TGF_TEXTURES; i ++) {
                const TextureStatus *s = ecs_get(world, ecs_lookup(world, tgf_textures[i]),
                    TextureStatus);
                ready += s && s->state == LoadReady;
            }

            images = 0;
            DIR *d = opendir(cache);
            struct dirent *entry;
            while (d && (entry = readdir(d))) {
                images += !strstr(entry->d_name, ".tmp") && (strstr(entry->d_name, ".png") ||
                    strstr(entry->d_name, ".hdr") || strstr(entry->d_name, ".tex"));
            }

            if (d) {
                closedir(d);
            }
        }

        test_int(ready, TGF_TEXTURES);
        test_int(images, TGF_IMAGES);
        if (pass == 1) {
            ecs_entity_t wave = ecs_lookup(world, "files.wave");
            ecs_set(world, wave, TextureNodePreview, {.size = 8, .rate = 60});
            const TextureNodePreviewStatus *p = NULL;
            for (f = 0; f < TGF_FRAMES && !(p && p->png); f ++) {
                ecs_progress(world, 1.0f / 60);
                box_render_sync(world);
                p = ecs_get(world, wave, TextureNodePreviewStatus);
            }

            test_assert(p != NULL);
            test_assert(p->png != NULL);
            const TextureGraphStats *stats = ecs_singleton_get(world, TextureGraphStats);
            test_assert(stats != NULL);
            test_assert(stats->evaluations > 0);
        }

        ecs_fini(world);
    }

    DIR *d = opendir(cache);
    struct dirent *entry;
    while ((entry = readdir(d))) {
        char file[512];
        snprintf(file, sizeof(file), "%s/%s", cache, entry->d_name);
        if (entry->d_name[0] != '.') {
            remove(file);
        }
    }

    closedir(d);
    rmdir(cache);
    rmdir(parent);
    remove(script);
    rmdir(dir);
}
#endif
