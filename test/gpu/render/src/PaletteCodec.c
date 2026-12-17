/**
 * @file PaletteCodec.c
 * @brief Tests for the block compression of the palette arrays of a Terrain on the GPU backend:
 * the codec follows the request and the features of the device, an uncompressed palette keeps
 * its formats, and each codec the device has decodes to its uncompressed palette within a
 * tolerance, in less memory.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <stdlib.h>
#include "gpu_probes.h"

void PaletteCodec_select_codec(void) {
    box_render_texture_codec_t requests[4] = { BOX_RENDER_CODEC_AUTO, BOX_RENDER_CODEC_NONE,
        BOX_RENDER_CODEC_BC, BOX_RENDER_CODEC_ASTC };
    box_render_texture_codec_t N = BOX_RENDER_CODEC_NONE, B = BOX_RENDER_CODEC_BC;
    box_render_texture_codec_t A = BOX_RENDER_CODEC_ASTC;

    // Per request: neither feature, BC only, ASTC only, both
    box_render_texture_codec_t expect[4][4] = {
        { N, B, A, B },
        { N, N, N, N },
        { N, B, N, B },
        { N, N, A, A }
    };
    int32_t r, f;
    for (r = 0; r < 4; r ++) {
        for (f = 0; f < 4; f ++) {
            test_int(box_render_texture_codec_select(requests[r], f & 1, (f & 2) != 0),
                expect[r][f]);
        }
    }
}

void PaletteCodec_auto_uses_device(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/palette_codec.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "palette_codec.land");
    test_assert(terrain != 0);

    box_render_gpu_device_t device = {0};
    box_render_gpu_stats_t stats = {0};
    const TerrainStatus *status = NULL;
    box_render_texture_codec_t expect = BOX_RENDER_CODEC_NONE;
    int32_t i;
    for (i = 0; i < 300; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        status = ecs_get(world, terrain, TerrainStatus);
        test_bool(box_render_gpu_device(world, &device), true);
        expect = box_render_texture_codec_select(BOX_RENDER_CODEC_AUTO, device.texture_bc,
            device.texture_astc);
        test_bool(box_render_gpu_stats(world, &stats), true);
        if (status && !status->pending && status->drawn &&
            stats.gauge.palette_codec == expect && stats.gauge.palette_bytes > 0)
        {
            break;
        }
    }

    printf("bc %d astc %d codec %d palette bytes %lld\n", device.texture_bc,
        device.texture_astc, stats.gauge.palette_codec, (long long)stats.gauge.palette_bytes);
    test_assert(device.ready);
    test_int(stats.gauge.palette_codec, expect);
    test_assert(stats.gauge.palette_bytes > 0);
    test_assert(stats.gauge.palette_bytes <= stats.gauge.blend_bytes);
    test_int(stats.count.errors, 0);
    ecs_fini(world);
}

void PaletteCodec_none_uncompressed(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1});
    box_render_gpu_options_t options;
    test_bool(box_render_gpu_get_options(world, &options), true);
    options.palette_codec = BOX_RENDER_CODEC_NONE;
    test_bool(box_render_gpu_set_options(world, &options), true);
    char *path = box_app_locate("test/assets/terrain/palette_codec.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "palette_codec.land");
    test_assert(terrain != 0);

    const TerrainStatus *status = NULL;
    int32_t i;
    for (i = 0; i < 300; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        status = ecs_get(world, terrain, TerrainStatus);
        if (i > 3 && status && !status->pending && status->drawn) {
            break;
        }
    }

    test_assert(status != NULL);
    test_int(status->pending, 0);
    box_gpu_t *gpu = box_gpu_inspect(world, "PaletteCodec_none_uncompressed");
    test_assert(gpu != NULL);
    int32_t count = ecs_vec_count(&gpu->blends->arrays), found = 0;
    box_gpu_blend_array_t **arrays = ecs_vec_first(&gpu->blends->arrays);
    for (i = 0; i < count; i ++) {
        box_gpu_blend_array_t *a = arrays[i];
        if (!a->key.palette || !a->texture) {
            continue;
        }

        WGPUTextureFormat format = wgpuTextureGetFormat(a->texture);
        test_int(a->key.codec, BOX_RENDER_CODEC_NONE);
        test_int(format, a->key.map == BOX_GPU_PALETTE_NORMAL
            ? WGPUTextureFormat_RG8Unorm : WGPUTextureFormat_RGBA8Unorm);
        found |= 1 << (a->key.map == BOX_GPU_PALETTE_ORMH ? 1
            : a->key.map == BOX_GPU_PALETTE_NORMAL ? 2 : 0);
    }

    test_int(found, 7);
    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_int(stats.gauge.palette_codec, BOX_RENDER_CODEC_NONE);
    test_assert(stats.gauge.palette_bytes > 0);
    test_int(stats.count.errors, 0);
    ecs_fini(world);
}

void PaletteCodec_encoded_matches_source(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1});
    box_render_gpu_options_t options;
    test_bool(box_render_gpu_get_options(world, &options), true);
    options.palette_codec = BOX_RENDER_CODEC_NONE;
    test_bool(box_render_gpu_set_options(world, &options), true);
    char *path = box_app_locate("test/assets/terrain/palette_codec.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "palette_codec.land");
    test_assert(terrain != 0);

    // The codecs the device has after the uncompressed palette, which is the reference
    box_render_gpu_device_t device;
    int32_t i, c, codecs = 1;
    for (i = 0; i < 300; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        const TerrainStatus *status = ecs_get(world, terrain, TerrainStatus);
        if (i > 3 && status && !status->pending && status->drawn) {
            break;
        }
    }

    test_bool(box_render_gpu_device(world, &device), true);
    box_render_texture_codec_t order[3] = { BOX_RENDER_CODEC_NONE, BOX_RENDER_CODEC_BC,
        BOX_RENDER_CODEC_ASTC };
    if (device.texture_bc) {
        order[codecs ++] = BOX_RENDER_CODEC_BC;
    }

    if (device.texture_astc) {
        order[codecs ++] = BOX_RENDER_CODEC_ASTC;
    }

    // The decoded texels of level 0 and 2 of each map and slice of the reference, the most
    // and mean error per channel in 0..255 that each codec may have per map, and the bytes of
    // the palette of each codec
    uint32_t maps[3] = { BOX_RENDER_BLEND_ALBEDO, BOX_GPU_PALETTE_ORMH,
        BOX_GPU_PALETTE_NORMAL };
    uint32_t levels[2] = { 0, 2 };
    float *reference[3][2][2] = {0};
    uint32_t widths[3][2] = {0}, heights[3][2] = {0}, slices[3] = {0};
    // The ORM channels of the asset are noises that do not follow each other, which a block
    // of one line of colors keeps worst; the height in alpha of BC has its own block
    float most[3] = { 8.0f, 64.0f, 6.0f };
    float mean[2][3] = {
        { 1.5f, 10.0f, 1.0f },
        { 2.0f, 12.0f, 1.5f }
    };
    float height_mean[2] = { 2.5f, 7.0f };
    int64_t bytes[3] = {0};
    for (c = 0; c < codecs; c ++) {
        box_render_texture_codec_t codec = order[c];
        box_render_gpu_stats_t stats = {0};
        box_gpu_blend_array_t *found[3] = {0};
        test_bool(box_render_gpu_get_options(world, &options), true);
        options.palette_codec = codec;
        test_bool(box_render_gpu_set_options(world, &options), true);
        for (i = 0; i < 300; i ++) {
            ecs_progress(world, 1.0f / 60.0f);
            box_render_sync(world);
            box_gpu_t *gpu = box_gpu_inspect(world, "PaletteCodec_encoded_matches_source");
            test_assert(gpu != NULL);
            int32_t a, count = ecs_vec_count(&gpu->blends->arrays), m;
            box_gpu_blend_array_t **arrays = ecs_vec_first(&gpu->blends->arrays);
            found[0] = found[1] = found[2] = NULL;
            for (a = 0; a < count; a ++) {
                for (m = 0; m < 3; m ++) {
                    if (arrays[a]->key.palette && arrays[a]->key.map == maps[m] &&
                        arrays[a]->key.codec == codec && arrays[a]->refs > 0 &&
                        arrays[a]->texture)
                    {
                        found[m] = arrays[a];
                    }
                }
            }

            test_bool(box_render_gpu_stats(world, &stats), true);
            if (i > 3 && found[0] && found[1] && found[2] &&
                stats.gauge.palette_codec == codec)
            {
                break;
            }
        }

        test_assert(found[0] && found[1] && found[2]);
        bytes[c] = (int64_t)(found[0]->bytes + found[1]->bytes + found[2]->bytes);
        box_gpu_t *gpu = box_gpu_inspect(world, "PaletteCodec_encoded_matches_source");
        int32_t m, s, l;
        for (m = 0; m < 3; m ++) {
            box_gpu_blend_array_t *a = found[m];
            if (!c) {
                slices[m] = a->key.count;
                test_assert(slices[m] >= 2);
            }

            test_int(a->key.count, slices[m]);
            for (s = 0; s < 2; s ++) {
                for (l = 0; l < 2; l ++) {
                    uint32_t w = wgpuTextureGetWidth(a->texture) >> levels[l];
                    uint32_t h = wgpuTextureGetHeight(a->texture) >> levels[l];
                    float *texels = ecs_os_malloc_n(float, (int32_t)(w * h * 4));
                    bool read = false;
                    int32_t tries;
                    for (tries = 0; !read && tries < 100; tries ++) {
                        read = box_gpu_read_palette(gpu, a, (uint32_t)s, levels[l], texels);
                        if (!read) {
                            ecs_progress(world, 1.0f / 60.0f);
                            box_render_sync(world);
                            gpu = box_gpu_inspect(world, "PaletteCodec_encoded_matches_source");
                        }
                    }

                    test_assert(read);
                    if (!c) {
                        reference[m][s][l] = texels;
                        widths[m][l] = w;
                        heights[m][l] = h;
                        continue;
                    }

                    test_int(w, widths[m][l]);
                    test_int(h, heights[m][l]);
                    float *ref = reference[m][s][l];
                    double sum[4] = {0};
                    float worst = 0.0f;
                    uint32_t t, ch;
                    for (t = 0; t < w * h; t ++) {
                        for (ch = 0; ch < 4; ch ++) {
                            uint32_t from = ch;
                            if (maps[m] == BOX_GPU_PALETTE_NORMAL) {
                                if (ch >= 2) {
                                    continue;
                                }

                                from = codec == BOX_RENDER_CODEC_ASTC && ch == 1 ? 3 : ch;
                            }

                            if (maps[m] == BOX_RENDER_BLEND_ALBEDO && ch == 3) {
                                continue;
                            }

                            float d = fabsf(texels[t * 4 + from] - ref[t * 4 + ch]) * 255.0f;
                            sum[ch] += d;
                            worst = d > worst ? d : worst;
                        }
                    }

                    for (ch = 0; ch < 4; ch ++) {
                        float avg = (float)(sum[ch] / (w * h));
                        printf("codec %d map %u slice %d level %u channel %u mean %.2f\n",
                            codec, maps[m], s, levels[l], ch, avg);
                        int32_t k = codec == BOX_RENDER_CODEC_BC ? 0 : 1;
                        test_assert(avg <= (maps[m] == BOX_GPU_PALETTE_ORMH && ch == 3
                            ? height_mean[k] : mean[k][m]));
                    }

                    printf("codec %d map %u slice %d level %u most %.1f\n", codec, maps[m], s,
                        levels[l], worst);
                    test_assert(worst <= most[m]);
                    ecs_os_free(texels);
                }
            }
        }

        test_int(stats.count.errors, 0);
    }

    // Albedo and ORMH take a byte per texel where they took four, the normal one where it took
    // two, but for the blocks of the levels below 4 texels
    for (c = 1; c < codecs; c ++) {
        printf("palette bytes: none %lld, codec %d %lld\n", (long long)bytes[0], order[c],
            (long long)bytes[c]);
        test_assert(bytes[c] * 10 >= bytes[0] * 3);
        test_assert(bytes[c] * 100 <= bytes[0] * 31);
    }

    int32_t m, s, l;
    for (m = 0; m < 3; m ++) {
        for (s = 0; s < 2; s ++) {
            for (l = 0; l < 2; l ++) {
                ecs_os_free(reference[m][s][l]);
            }
        }
    }

    ecs_fini(world);
}

void PaletteCodec_distant_material(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/palette_codec.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "palette_codec.land");
    ecs_entity_t green = ecs_lookup(world, "palette_codec.green");
    ecs_entity_t extra = ecs_new(world);
    ecs_set(world, extra, TerrainMaterial, {.size = 6});
    PbrTextures textures = *ecs_get(world, green, PbrTextures);
    ecs_set_ptr(world, extra, PbrTextures, &textures);
    ecs_entity_t biome = ecs_new(world);
    Biome *b = ecs_ensure(world, biome, Biome);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){ .material = extra };
    ecs_modified(world, biome, Biome);
    ecs_entity_t area = ecs_new_w_pair(world, EcsChildOf, terrain);
    ecs_set(world, area, Rectangle, {.size = {10, 10}});
    int64_t bytes = 0;
    for (int step = 0; step < 4; step ++) {
        if (step) {
            ecs_set(world, area, Position, {step == 2 ? 0 : 100000, 0, 0});
            ecs_set(world, area, TerrainArea, {.biome = biome, .opacity = 1});
        }
        box_render_gpu_stats_t stats = {0};
        int idle = 0;
        for (int frame = 0; frame < 300 && idle < 12; frame ++) {
            ecs_progress(world, 1.0f / 60.0f);
            box_render_sync(world);
            test_assert(box_render_gpu_stats(world, &stats));
            const TerrainStatus *status = ecs_get(world, terrain, TerrainStatus);
            idle = status && status->drawn && !status->pending && stats.gauge.palette_bytes
                ? idle + 1 : 0;
        }
        test_int(idle, 12);
        test_int(stats.count.errors, 0);
        if (!step) {
            bytes = stats.gauge.palette_bytes;
        } else if (step == 2) {
            test_assert(stats.gauge.palette_bytes > bytes);
        } else {
            test_int(stats.gauge.palette_bytes, bytes);
        }
    }
    ecs_fini(world);
}
