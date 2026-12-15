/**
 * @file TextureNodeKind.c
 * @brief Test the kinds and defaults of texture graph nodes, without a device.
 */

#include <box.h>
#include <bake_test.h>
#include <string.h>

/** The value of a blur has the type of its input: a scalar blur into an input that expects a
 * vector fails the graph. TextureNodeKind describes the two passes. */
void TextureNodeKind_blur_follows_input_type(void) {
    // textures/graph
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t uv = ecs_new(world);
    ecs_entity_t channel = ecs_new(world);
    ecs_entity_t blur = ecs_new(world);
    ecs_entity_t split = ecs_new(world);
    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, uv, TexCoords, {.scale = 1});
    ecs_set(world, channel, TexSplit, {.input = uv, .channel = ChannelR});
    ecs_set(world, blur, TexBlur, {.input = channel, .radius = 8});
    ecs_set(world, split, TexSplit, {.input = blur});
    ecs_set(world, tex, TextureGraph, {.output = split, .width = 8, .height = 8,
        .format = GraphHdr});
    ecs_log_set_level(-4);
    ecs_progress(world, 0);
    ecs_log_set_level(-1);
    const TextureStatus *status = ecs_get(world, tex, TextureStatus);
    test_assert(status != NULL);
    test_int(status->state, LoadFailed);
    test_assert(status->error != NULL);
    test_assert(strstr(status->error, "Scalar") != NULL);

    const TextureNodeKind *kind = ecs_get(world, ecs_id(TexBlur), TextureNodeKind);
    test_assert(kind != NULL);
    test_int(kind->passes, 2);
    test_bool(kind->neighbourhood, true);
    test_int(kind->output, TexAny);
    test_int(kind->inputs[0].type, TexAny);
    ecs_fini(world);
}

/** TexErosion defaults to five octaves of frequency 4 and is registered as a scalar node. */
void TextureNodeKind_erosion_defaults(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t e = ecs_new(world);
    ecs_add(world, e, TexErosion);
    const TexErosion *erosion = ecs_get(world, e, TexErosion);
    test_flt(erosion->frequency, 4);
    test_int(erosion->octaves, 5);
    test_flt(erosion->lacunarity, 2);
    test_flt(erosion->gain, 0.5f);
    test_flt(erosion->scale, 1);
    test_flt(erosion->branch, 1);
    test_int(erosion->seed, 0);
    test_assert(erosion->slope == 0);
    test_assert(erosion->coords == 0);
    test_assert(ecs_lookup(world, "box.texture.nodes.Erosion") == ecs_id(TexErosion));
    test_assert(ecs_lookup(world, "box.texture.nodes.Center") == ecs_id(TexCenter));
    const TextureNodeKind *kind = ecs_get(world, ecs_id(TexErosion), TextureNodeKind);
    test_assert(kind != NULL);
    test_int(kind->output, TexScalar);
    test_int(kind->input_count, 2);
    test_bool(kind->neighbourhood, false);
    ecs_fini(world);
}

void TextureNodeKind_ground_kinds(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t e = ecs_new(world);
    ecs_add(world, e, TexWindShadow);
    const TexWindShadow *wind = ecs_get(world, e, TexWindShadow);
    test_flt(wind->direction[0], 1);
    test_flt(wind->direction[1], 0);
    test_flt(wind->angle_min, 5);
    test_flt(wind->angle_max, 15);
    test_flt(wind->length_min, 1.5f);
    test_flt(wind->length_max, 4.5f);
    test_flt(wind->taper, 0.3f);
    test_flt(wind->reach, 64);
    test_flt(wind->height_min, 1);
    test_flt(wind->windward, 0.6f);
    test_flt(wind->windward_reach, 8);
    test_assert(ecs_lookup(world, "box.texture.nodes.WindShadow") == ecs_id(TexWindShadow));
    test_assert(ecs_lookup(world, "box.texture.nodes.Footprint") == ecs_id(TexFootprint));
    const TextureNodeKind *kind = ecs_get(world, ecs_id(TexWindShadow), TextureNodeKind);
    test_assert(kind != NULL);
    test_int(kind->output, TexScalar);
    test_int(kind->input_count, 2);
    test_bool(kind->neighbourhood, true);
    kind = ecs_get(world, ecs_id(TexFootprint), TextureNodeKind);
    test_assert(kind != NULL);
    test_int(kind->output, TexVector);
    test_int(kind->input_count, 0);
    test_str(kind->array, "shapes");
    test_int(kind->array_max, BOX_TEX_FOOTPRINT_SHAPES);
    ecs_fini(world);
}
