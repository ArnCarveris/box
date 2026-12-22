/**
 * @file TextureMappingShapes.c
 * @brief Tests for MappingObject on generated shapes: a BeveledPrism projects its texture as a
 * Box of the same size does, and a Roof repeats its texture every size units along its slopes.
 *
 * Each test renders a shape and its reference side by side, 5 units apart along x and turned
 * alike, in an ortho view with 16 pixels per unit, so the two show 80 columns apart. The texture
 * is emissive on a black, rough metal so the light and shadows do not take part.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <stdlib.h>
#include "render.h"
#include "../app/watch.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

/** Side of the square surface in pixels: 16 pixels per unit of the ortho view */
#define MAPPING_SHAPES_PX 160

/** Height of the ortho view in world units */
#define MAPPING_SHAPES_HEIGHT 10.0f

/** Columns between the shape and its reference, 5 units apart */
#define MAPPING_SHAPES_SHIFT 80

/** Channel delta above which a pixel differs, and the most pixels that may differ */
#define MAPPING_SHAPES_PIXEL_DELTA 24
#define MAPPING_SHAPES_MAX_PIXELS 40

/** The faces of a BeveledPrism with the footprint and depth of a Box, seen on two walls and its
 * top, show the MappingObject texture of the Box: the walls and the cap project over the
 * size as the faces of the Box do, instead of stretching one repeat over each face. */
void TextureMappingShapes_prism_matches_box(void) {
    // materials/texture_mapping
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;

    char *checker = box_file_locate("test/integration/visual/assets/checker.png");
    test_assert(checker != NULL);
    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = checker});

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 6, 8});
    ecs_set(world, camera, Rotation, {-0.6f, 0, 0});
    ecs_set(world, camera, Camera, {.ortho = true, .ortho_height = MAPPING_SHAPES_HEIGHT,
        .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});

    test_assert(ecs_script_run(world, "shapes",
        "using box.transform\n"
        "using box.geometry\n"
        "using box.material\n"
        "prefab checker_material {\n"
        "  Rgb: {0, 0, 0}\n"
        "  PbrMaterial: {metallic: 1, roughness: 1}\n"
        "  Emissive: {strength: 1, color: {255, 255, 255}}\n"
        "  texture.Mapping: {mode: MappingObject, size: 0.7}\n"
        "}\n"
        "box : checker_material {\n"
        "  Position: {-2.5, 0, 0}\n"
        "  Rotation: {0, 0.5, 0}\n"
        "  Box: {2, 1.6, 2}\n"
        "}\n"
        "prism : checker_material {\n"
        "  Position: {2.5, 0, 0}\n"
        "  Rotation: {0, 0.5, 0}\n"
        "  BeveledPrism: {footprint: [{-1, -1}, {1, -1}, {1, 1}, {-1, 1}], depth: 1.6}\n"
        "}\n", NULL) == 0);
    ecs_entity_t shapes[2] = { ecs_lookup(world, "box"), ecs_lookup(world, "prism") };
    int32_t i;
    for (i = 0; i < 2; i ++) {
        test_assert(shapes[i] != 0);
        ecs_set(world, shapes[i], PbrTextures, {.emissive = tex});
    }

    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = MAPPING_SHAPES_PX, .height = MAPPING_SHAPES_PX,
        .write_to_file = "mapping_shapes_prism.png", .resolution_scale = 1});

    int32_t frames = 0;
    ecs_progress(world, 0);
    while (ecs_get(world, tex, TextureStatus) &&
        ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100)
    {
        ecs_progress(world, 0);
        frames ++;
    }

    test_int(ecs_get(world, tex, TextureStatus)->state, LoadReady);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/mapping_shapes_prism.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    test_int(w, MAPPING_SHAPES_PX);
    test_int(h, MAPPING_SHAPES_PX);

    int32_t x, y, c, lo = 255, hi = 0, lit = 0, count = 0;
    for (y = 0; y < MAPPING_SHAPES_PX; y ++) {
        for (x = 0; x < MAPPING_SHAPES_PX - MAPPING_SHAPES_SHIFT; x ++) {
            const unsigned char *a = &img[(y * MAPPING_SHAPES_PX + x) * 4];
            const unsigned char *b = &img[(y * MAPPING_SHAPES_PX + x + MAPPING_SHAPES_SHIFT) * 4];
            int32_t off = 0;
            for (c = 0; c < 3; c ++) {
                int32_t d = abs((int32_t)a[c] - (int32_t)b[c]);
                off = d > off ? d : off;
            }

            count += off > MAPPING_SHAPES_PIXEL_DELTA;
            if (a[0] || a[1] || a[2]) {
                lit ++;
                lo = a[1] < lo ? a[1] : lo;
                hi = a[1] > hi ? a[1] : hi;
            }
        }
    }

    test_assert(lit > 1000);
    test_assert(hi - lo > 64);
    test_assert(count <= MAPPING_SHAPES_MAX_PIXELS);

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(checker);
    ecs_fini(world);
}

/** A Roof with a MappingObject of size 0.7 shows the texture of the same Roof with its UVs, which
 * are lengths along the eaves and down the slopes, scaled by one over 0.7: a repeat every 0.7
 * units along every slope, instead of the projection that stretches it down the slopes. */
void TextureMappingShapes_roof_object_matches_uv_lengths(void) {
    // materials/texture_mapping
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;

    char *checker = box_file_locate("test/integration/visual/assets/checker.png");
    test_assert(checker != NULL);
    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = checker});

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 6, 8});
    ecs_set(world, camera, Rotation, {-0.6f, 0, 0});
    ecs_set(world, camera, Camera, {.ortho = true, .ortho_height = MAPPING_SHAPES_HEIGHT,
        .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});

    test_assert(ecs_script_run(world, "roofs",
        "using box.transform\n"
        "using box.geometry\n"
        "using box.material\n"
        "prefab checker_material {\n"
        "  Rgb: {0, 0, 0}\n"
        "  PbrMaterial: {metallic: 1, roughness: 1}\n"
        "  Emissive: {strength: 1, color: {255, 255, 255}}\n"
        "}\n"
        "object_roof : checker_material {\n"
        "  Position: {-2.5, -0.5, 0}\n"
        "  Rotation: {0, 0.5, 0}\n"
        "  Roof: {footprint: [{-1.3, 1}, {1.3, 1}, {1.3, -1}, {-1.3, -1}], pitch: 0.6}\n"
        "  texture.Mapping: {mode: MappingObject, size: 0.7}\n"
        "}\n"
        "uv_roof : checker_material {\n"
        "  Position: {2.5, -0.5, 0}\n"
        "  Rotation: {0, 0.5, 0}\n"
        "  Roof: {footprint: [{-1.3, 1}, {1.3, 1}, {1.3, -1}, {-1.3, -1}], pitch: 0.6}\n"
        "  texture.Transform: {scale_x: 1.4285714, scale_y: 1.4285714}\n"
        "}\n", NULL) == 0);
    ecs_entity_t roofs[2] = { ecs_lookup(world, "object_roof"), ecs_lookup(world, "uv_roof") };
    int32_t i;
    for (i = 0; i < 2; i ++) {
        test_assert(roofs[i] != 0);
        ecs_set(world, roofs[i], PbrTextures, {.emissive = tex});
    }

    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = MAPPING_SHAPES_PX, .height = MAPPING_SHAPES_PX,
        .write_to_file = "mapping_shapes_roof.png", .resolution_scale = 1});

    int32_t frames = 0;
    ecs_progress(world, 0);
    while (ecs_get(world, tex, TextureStatus) &&
        ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100)
    {
        ecs_progress(world, 0);
        frames ++;
    }

    test_int(ecs_get(world, tex, TextureStatus)->state, LoadReady);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/mapping_shapes_roof.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    test_int(w, MAPPING_SHAPES_PX);
    test_int(h, MAPPING_SHAPES_PX);

    int32_t x, y, c, lo = 255, hi = 0, lit = 0, count = 0;
    for (y = 0; y < MAPPING_SHAPES_PX; y ++) {
        for (x = 0; x < MAPPING_SHAPES_PX - MAPPING_SHAPES_SHIFT; x ++) {
            const unsigned char *a = &img[(y * MAPPING_SHAPES_PX + x) * 4];
            const unsigned char *b = &img[(y * MAPPING_SHAPES_PX + x + MAPPING_SHAPES_SHIFT) * 4];
            int32_t off = 0;
            for (c = 0; c < 3; c ++) {
                int32_t d = abs((int32_t)a[c] - (int32_t)b[c]);
                off = d > off ? d : off;
            }

            count += off > MAPPING_SHAPES_PIXEL_DELTA;
            if (a[0] || a[1] || a[2]) {
                lit ++;
                lo = a[1] < lo ? a[1] : lo;
                hi = a[1] > hi ? a[1] : hi;
            }
        }
    }

    test_assert(lit > 1000);
    test_assert(hi - lo > 64);
    test_assert(count <= MAPPING_SHAPES_MAX_PIXELS);

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(checker);
    ecs_fini(world);
}
