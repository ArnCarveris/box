/**
 * @file TextureGraph.c
 * @brief Tests for TextureGraph: node kinds, the build of graphs, their validation, their hashes
 * and the compiled graphs the null backend receives.
 */

#include <box.h>
#include <bake_test.h>
#include <string.h>
#include "texture.h"
#include "render.h"
#include "packet_texture_graph.h"
#include <box_render_null.h>

/** The authoring example of TextureGraph */
#define GRAPH_PLATING "test/assets/textures/graph/plating.flecs"

/** Coordinates turned, scaled and warped by TexTransform and TexWarp */
#define GRAPH_COORDS "test/assets/textures/graph/coords.flecs"

/** A graph whose output node gets its node component after the graph */
#define GRAPH_DECLARED_AFTER "test/assets/textures/graph/declared_after.flecs"

/** Billow noise at coordinates warped by a vector of noise */
#define GRAPH_NOISE "test/assets/textures/graph/noise.flecs"

/** A rocky world and a gas giant whose maps are graphs on the sphere domain, as templates */
#define GRAPH_PLANET "test/assets/textures/graph/planet.flecs"

/** The nebula of the background of the planet scene, a static graph on the sphere domain */
#define GRAPH_NEBULA "test/assets/textures/graph/nebula.flecs"

/** Rain on puddles: layers whose normal is a graph of TexRipples at density 1 and 0.3 */
#define GRAPH_RIPPLES "test/assets/textures/ripples/rain.flecs"

/** Node literals that leave members out */
#define GRAPH_DEFAULTS "test/assets/textures/graph/defaults.flecs"

#define GRAPH_STONE "test/assets/textures/graph/stone.flecs"

/** Node of a scalar kind registered by the tests, as an application registers its own */
typedef struct TestScalar {
    float value;        /**< Parameter */
    ecs_entity_t in;    /**< Scalar input node */
    float in_value;     /**< Value of in without a node */
} TestScalar;

/** WGSL of TestScalar */
static const char *test_scalar_wgsl =
    "fn test_scalar(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {\n"
    "    return vec4f(bitcast<f32>(p[0].x) * i[0].x, 0.0, 0.0, 0.0);\n"
    "}\n";

/** Create a headless world.
 *
 * @return The world
 */
static ecs_world_t* world_new(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    return world;
}

/** Create a headless world that renders with a null backend.
 *
 * @param null Receives the null backend, freed by the caller after ecs_fini
 * @return The world
 */
static ecs_world_t* world_null(
    box_render_null_t **null)
{
    ecs_world_t *world = world_new();
    *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(*null);
    box_render_set_backend(world, &backend);

    return world;
}

/** Register TestScalar and its node kind.
 *
 * @param world The world
 * @return The id of the kind
 */
static int32_t register_scalar(
    ecs_world_t *world)
{
    ecs_entity_t c = ecs_component(world, {
        .entity = ecs_entity(world, { .name = "TestScalar" }),
        .type.size = ECS_SIZEOF(TestScalar),
        .type.alignment = ECS_ALIGNOF(TestScalar)
    });

    return box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = c,
        .output = TexScalar,
        .inputs = {
            { "in", offsetof(TestScalar, in), TexScalar, "in_value",
              offsetof(TestScalar, in_value) }
        },
        .params = {{ "value", offsetof(TestScalar, value), 4, BOX_TEXTURE_PARAM_F32 }},
        .function = "test_scalar",
        .source = test_scalar_wgsl,
        .flags = BOX_TEXTURE_NODE_ANIMATED
    });
}

/** Set a TestScalar on an entity.
 *
 * @param world The world
 * @param e The entity
 * @param value Its parameter
 * @param in Its input node, 0 for none
 */
static void set_scalar(
    ecs_world_t *world,
    ecs_entity_t e,
    float value,
    ecs_entity_t in)
{
    ecs_entity_t c = ecs_lookup(world, "TestScalar");
    TestScalar s = { .value = value, .in = in, .in_value = 3 };
    ecs_set_id(world, e, c, ECS_SIZEOF(TestScalar), &s);
}

/** Load a script from the repository.
 *
 * @param world The world
 * @param file The script, from the repository root
 */
static void run_file(
    ecs_world_t *world,
    const char *file)
{
    char *path = box_app_locate(file);
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
}

/** Get the registry entry of a texture entity.
 *
 * @param world The world
 * @param tex The texture entity
 * @return The entry
 */
static const box_texture_t* entry_of(
    ecs_world_t *world,
    ecs_entity_t tex)
{
    box_textures_t *t = box_textures_get(world);
    test_assert(t != NULL);
    box_texture_t *entry = box_texture_entry(t, tex);
    test_assert(entry != NULL);

    return entry;
}

/** Get the compiled graph of a texture entity.
 *
 * @param world The world
 * @param tex The texture entity
 * @return The compiled graph
 */
static const box_texture_graph_t* graph_of(
    ecs_world_t *world,
    ecs_entity_t tex)
{
    const box_texture_graph_t *graph = entry_of(world, tex)->graph;
    test_assert(graph != NULL);

    return graph;
}

/** Get the status of a texture entity after a frame.
 *
 * @param world The world
 * @param tex The texture entity
 * @return The status
 */
static const TextureStatus* frame_status(
    ecs_world_t *world,
    ecs_entity_t tex)
{
    ecs_progress(world, 0);
    const TextureStatus *status = ecs_get(world, tex, TextureStatus);
    test_assert(status != NULL);

    return status;
}

/** Check that a texture failed with an error that contains two strings.
 *
 * @param world The world
 * @param tex The texture entity
 * @param a The first string
 * @param b The second string
 */
static void test_failed(
    ecs_world_t *world,
    ecs_entity_t tex,
    const char *a,
    const char *b)
{
    const TextureStatus *status = ecs_get(world, tex, TextureStatus);
    test_assert(status != NULL);
    test_int(status->state, LoadFailed);
    test_assert(status->error != NULL);
    if (!strstr(status->error, a) || !strstr(status->error, b)) {
        printf("error: %s\n", status->error);
    }

    test_assert(strstr(status->error, a) != NULL);
    test_assert(strstr(status->error, b) != NULL);
}

/** Get the kind id of a node component.
 *
 * @param world The world
 * @param component The component
 * @return The id of its kind
 */
static int32_t kind_id(
    ecs_world_t *world,
    ecs_entity_t component)
{
    const TextureNodeKind *kind = ecs_get(world, component, TextureNodeKind);
    test_assert(kind != NULL);

    return kind->id;
}

/** Create a graph of a constant times the coordinates.
 *
 * @param world The world
 * @param tex Receives the texture entity
 * @param uv Receives the coordinates node
 * @param constant Receives the constant node
 * @param math Receives the multiply node, the output
 */
static void make_graph(
    ecs_world_t *world,
    ecs_entity_t *tex,
    ecs_entity_t *uv,
    ecs_entity_t *constant,
    ecs_entity_t *math)
{
    *tex = ecs_entity(world, { .name = "graph" });
    *uv = ecs_entity(world, { .name = "uv" });
    *constant = ecs_entity(world, { .name = "constant" });
    *math = ecs_entity(world, { .name = "math" });
    ecs_set(world, *uv, TexCoords, { .scale = 0 });
    ecs_set(world, *constant, TexConstant, { .value = { 0.25f, 0.5f, 0.75f, 1 } });
    ecs_set(world, *math, TexMultiply, { .a = *uv, .b = *constant });
    ecs_set(world, *tex, TextureGraph, { .output = *math, .width = 32, .height = 16 });
}

void TextureGraph_builtin_kinds(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t uv = ecs_new(world);
    ecs_entity_t height = ecs_new(world);
    ecs_entity_t time = ecs_new(world);
    ecs_set(world, uv, TexCoords, { .scale = 0 });
    ecs_set(world, height, TexSplit, { .input = uv, .channel = ChannelG });
    ecs_set(world, time, TexTime, { .scale = 2, .offset = 0.5f });

    ecs_entity_t normal = ecs_new(world);
    ecs_entity_t distance = ecs_new(world);
    ecs_entity_t cells = ecs_new(world);
    ecs_entity_t combine = ecs_new(world);
    ecs_entity_t splat = ecs_new(world);
    ecs_entity_t noise = ecs_new(world);
    ecs_entity_t ripples = ecs_new(world);
    ecs_entity_t blocks = ecs_new(world);
    ecs_entity_t ramp = ecs_new(world);
    ecs_entity_t curve = ecs_new(world);
    ecs_set(world, normal, TexNormal, { .height = height, .strength = 2 });
    ecs_set(world, distance, TexDistance, { .input = height, .range = 8 });
    ecs_set(world, cells, TexCells, { .count = 40, .jitter = 1, .seed = 6,
        .distance = CellsEdge, .evolve_value = 2.5f });
    ecs_set(world, combine, TexCombine, { .g = height, .r_value = 0.25f, .b_value = 0.5f,
        .a_value = 1 });
    ecs_set(world, splat, TexSplat, { .in = time });
    ecs_set(world, noise, TexNoise, { .frequency = 4, .octaves = 3 });
    ecs_add(world, ripples, TexRipples);
    ecs_set(world, blocks, TexBlocks, { .courses = 4, .per_course = 3, .gap = 0.02f });
    ecs_set(world, ramp, TexRamp, { .input = height,
        .keys = BOX_VEC_VIEW(TextureGenKey, {0.2f, {255, 0, 51}}, {0.8f, {0, 255, 0}}) });
    ecs_set(world, curve, TexCurve, { .input = height, .curve = { .kind = CurveCatmullRom,
        .keys = BOX_CURVE_KEYS({0, 0.2f}, {0.4f, 1}, {1, 0.5f}) } });

    const TextureGraph graphs[] = {
        { .output = normal, .width = 32, .height = 16, .format = GraphLinear },
        { .output = distance, .width = 32, .height = 16, .domain = DomainSphere },
        { .output = cells, .width = 16, .height = 16 },
        { .output = combine, .width = 8 },
        { .output = splat, .width = 8 },
        { .output = noise, .width = 8 },
        { .output = ripples, .width = 16, .height = 16 },
        { .output = blocks, .width = 32, .height = 32 },
        { .output = ramp, .width = 8 },
        { .output = curve, .width = 8 }
    };
    ecs_entity_t tex[10];
    int32_t i, count = (int32_t)(sizeof(graphs) / sizeof(graphs[0]));
    for (i = 0; i < count; i ++) {
        tex[i] = ecs_new(world);
        ecs_set_ptr(world, tex[i], TextureGraph, &graphs[i]);
    }

    ecs_progress(world, 0);
    for (i = 0; i < count; i ++) {
        test_int(ecs_get(world, tex[i], TextureStatus)->state, LoadReady);
    }

    ecs_entity_t slope = ecs_new(world);
    ecs_entity_t wrong = ecs_new(world);
    ecs_set(world, slope, TexSlope, { .height = uv });
    ecs_set(world, wrong, TexDistance, { .input = uv, .range = 4 });
    ecs_log_set_level(-4);
    ecs_set(world, tex[0], TextureGraph, { .output = slope, .width = 32, .height = 16 });
    ecs_set(world, tex[1], TextureGraph, { .output = wrong, .width = 32, .height = 16 });
    ecs_progress(world, 0);
    for (i = 0; i < 2; i ++) {
        const TextureStatus *status = ecs_get(world, tex[i], TextureStatus);
        test_int(status->state, LoadFailed);
        test_assert(strstr(status->error, "expects Scalar") != NULL);
    }

    ecs_fini(world);
}

void TextureGraph_structure_and_params(void) {
    // materials/textures
    box_render_null_t *null = NULL;
    ecs_world_t *world = world_null(&null);
    ecs_entity_t tex, uv, constant, math;
    make_graph(world, &tex, &uv, &constant, &math);
    ecs_entity_t uv2 = ecs_new(world);
    ecs_entity_t constant2 = ecs_new(world);
    ecs_entity_t math2 = ecs_new(world);
    ecs_entity_t tex2 = ecs_new(world);
    ecs_set(world, uv2, TexCoords, { .scale = 3 });
    ecs_set(world, constant2, TexConstant, { .value = { 1, 1, 1, 1 } });
    ecs_set(world, math2, TexMultiply, { .a = uv2, .b = constant2 });
    ecs_set(world, tex2, TextureGraph, { .output = math2, .width = 8 });
    ecs_progress(world, 0);
    box_render_sync(world);
    uint32_t handle = entry_of(world, tex)->handle;
    const box_render_texture_graph_t *g = box_render_null_texture_graph(null, handle);
    const box_render_texture_graph_t *other = box_render_null_texture_graph(null,
        entry_of(world, tex2)->handle);
    test_assert(g != NULL && other != NULL);
    test_assert(g->structure_hash == other->structure_hash);
    test_assert(g->param_hash != other->param_hash);
    test_flt(g->rate, 0);
    uint64_t structure = g->structure_hash, params = g->param_hash;

    ecs_set(world, constant, TexConstant, { .value = { 1, 0, 0, 1 } });
    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(ecs_get(world, tex, TextureStatus)->revision, 2);
    g = box_render_null_texture_graph(null, handle);
    test_assert(g->structure_hash == structure);
    test_assert(g->param_hash != params);
    params = g->param_hash;

    TextureGraph *graph = ecs_get_mut(world, tex, TextureGraph);
    graph->rate = 12;
    ecs_modified(world, tex, TextureGraph);
    ecs_progress(world, 0);
    box_render_sync(world);
    g = box_render_null_texture_graph(null, handle);
    test_flt(g->rate, 12);
    test_assert(g->structure_hash == structure);
    test_assert(g->param_hash == params);

    ecs_set(world, math, TexMultiply, { .a = uv, .b_value = { 0.25f, 0.5f, 0.75f, 1 } });
    ecs_progress(world, 0);
    box_render_sync(world);
    g = box_render_null_texture_graph(null, handle);
    test_int(g->node_count, 2);
    test_assert(g->structure_hash != structure);

    ecs_fini(world);
    box_render_null_free(null);
}

void TextureGraph_revision(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t tex, uv, constant, math;
    make_graph(world, &tex, &uv, &constant, &math);
    ecs_entity_t other = ecs_new(world);
    ecs_set(world, other, TexConstant, { .value = { 1, 1, 1, 1 } });
    test_int(frame_status(world, tex)->revision, 1);

    ecs_set(world, tex, TextureGraph, { .output = math, .width = 32, .height = 16 });
    test_int(frame_status(world, tex)->revision, 1);
    ecs_set(world, constant, TexConstant, { .value = { 0.25f, 0.5f, 0.75f, 1 } });
    test_int(frame_status(world, tex)->revision, 1);
    ecs_set(world, other, TexConstant, { .value = { 0, 1, 1, 1 } });
    test_int(frame_status(world, tex)->revision, 1);

    ecs_set(world, constant, TexConstant, { .value = { 1, 2, 3, 4 } });
    test_int(frame_status(world, tex)->revision, 2);

    ecs_set(world, tex, TextureGraph, { .output = math, .width = 64, .height = 16 });
    const TextureStatus *status = frame_status(world, tex);
    test_int(status->state, LoadReady);
    test_int(status->revision, 3);
    test_int(ecs_get(world, tex, Texture)->width, 64);

    ecs_remove(world, constant, TexConstant);
    ecs_set(world, constant, TexCoords, { .scale = 2 });
    status = frame_status(world, tex);
    test_int(status->state, LoadReady);
    test_int(status->revision, 4);

    ecs_fini(world);
}

void TextureGraph_script(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    run_file(world, GRAPH_PLATING);
    ecs_entity_t tex = ecs_lookup(world, "plating");
    ecs_entity_t uv = ecs_lookup(world, "plating.uv");
    ecs_entity_t bright = ecs_lookup(world, "plating.bright");
    ecs_entity_t tinted = ecs_lookup(world, "plating.tinted");
    test_assert(tex && uv && bright && tinted);
    test_assert(ecs_get(world, tex, TextureGraph)->output == tinted);

    const TextureStatus *status = frame_status(world, tex);
    test_int(status->state, LoadReady);
    test_int(status->revision, 1);
    test_assert(status->error == NULL);
    test_int(ecs_get(world, tex, Texture)->width, 1024);
    test_int(ecs_get(world, tex, Texture)->height, 1024);

    const box_texture_graph_t *graph = graph_of(world, tex);
    test_int(graph->node_count, 3);
    test_int(graph->width, 1024);
    test_int(graph->height, 1024);
    test_int(graph->domain, DomainPlane);
    test_int(graph->format, GraphColor);
    test_assert(graph->nodes[0].entity == uv);
    test_assert(graph->nodes[1].entity == bright);
    test_assert(graph->nodes[2].entity == tinted);
    test_int(graph->nodes[0].kind, kind_id(world, ecs_id(TexCoords)));
    test_int(graph->nodes[1].kind, kind_id(world, ecs_id(TexMultiply)));
    test_int(graph->nodes[2].kind, kind_id(world, ecs_id(TexAdd)));
    test_int(graph->nodes[1].inputs[0], 0);
    test_int(graph->nodes[1].inputs[1], -1);
    test_int(graph->nodes[1].inputs[2], -1);
    test_int(graph->nodes[2].inputs[0], 1);
    test_int(graph->nodes[2].inputs[1], -1);

    const box_texture_graph_node_t *node = &graph->nodes[2];
    test_int(node->param_size, 48);
    test_int(graph->param_size, 16 + 48 + 48);
    uint32_t types;
    float b[4];
    ecs_os_memcpy(&types, graph->params + node->params, 4);
    ecs_os_memcpy(b, graph->params + node->params + 16 + 16, 16);
    test_uint(types, 1u << 4);
    test_flt(b[0], 0.2f);
    test_flt(b[1], 0.1f);
    test_flt(b[2], 0.05f);
    test_flt(b[3], 0.0f);
    ecs_os_memcpy(&types, graph->params + graph->nodes[1].params, 4);
    test_uint(types, 1u << 4);

    ecs_fini(world);
}

void TextureGraph_script_declared_after(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    run_file(world, GRAPH_DECLARED_AFTER);
    ecs_entity_t tex = ecs_lookup(world, "panel");
    test_assert(tex != 0);
    const TextureStatus *status = frame_status(world, tex);
    test_int(status->state, LoadReady);
    test_int(ecs_get(world, tex, Texture)->width, 64);
    test_int(ecs_get(world, tex, Texture)->height, 32);
    const box_texture_graph_t *graph = graph_of(world, tex);
    test_int(graph->node_count, 2);
    test_int(graph->format, GraphLinear);
    test_bool(entry_of(world, tex)->single_channel, false);

    float c[4];
    ecs_os_memcpy(c, graph->params + graph->nodes[1].params + 16 + 2 * 16, 16);
    test_flt(c[0], 0.5f);
    test_flt(c[3], 0.5f);
    float scale;
    ecs_os_memcpy(&scale, graph->params + graph->nodes[0].params, 4);
    test_flt(scale, 2.0f);

    ecs_fini(world);
}

void TextureGraph_node_set_next_frame(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t node = ecs_entity(world, { .name = "later" });
    ecs_entity_t tex = ecs_entity(world, { .name = "waits" });
    ecs_set(world, tex, TextureGraph, { .output = node, .width = 8 });
    test_int(frame_status(world, tex)->state, LoadPending);
    test_assert(entry_of(world, tex)->graph == NULL);

    ecs_set(world, node, TexConstant, { .value = { 1, 0, 0, 1 } });
    const TextureStatus *status = frame_status(world, tex);
    test_int(status->state, LoadReady);
    test_int(status->revision, 1);
    test_int(graph_of(world, tex)->node_count, 1);

    ecs_fini(world);
}

void TextureGraph_default_size(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t node = ecs_new(world);
    ecs_set(world, node, TexConstant, { .value = { 1, 1, 1, 1 } });
    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TextureGraph, { .output = node });
    test_int(frame_status(world, tex)->state, LoadReady);
    test_int(ecs_get(world, tex, Texture)->width, 512);
    test_int(ecs_get(world, tex, Texture)->height, 512);

    ecs_entity_t wide = ecs_new(world);
    ecs_set(world, wide, TextureGraph, { .output = node, .width = 64 });
    test_int(frame_status(world, wide)->state, LoadReady);
    test_int(ecs_get(world, wide, Texture)->height, 64);

    ecs_fini(world);
}

void TextureGraph_capped_by_quality(void) {
    // materials/textures
    box_render_null_t *null = NULL;
    ecs_world_t *world = world_null(&null);
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {
        .width = 64, .height = 64, .texture_quality = TextureQualityLow });
    ecs_entity_t node = ecs_new(world);
    ecs_set(world, node, TexConstant, { .value = { 1, 1, 1, 1 } });
    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TextureGraph, { .output = node, .width = 1024, .height = 256 });
    test_int(frame_status(world, tex)->state, LoadReady);
    test_int(ecs_get(world, tex, Texture)->width, 512);
    test_int(ecs_get(world, tex, Texture)->height, 128);
    test_int(graph_of(world, tex)->width, 512);

    ecs_fini(world);
    box_render_null_free(null);
}

void TextureGraph_single_format(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t node = ecs_new(world);
    ecs_set(world, node, TexConstant, { .value = { 1, 1, 1, 1 } });
    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TextureGraph, {
        .output = node, .width = 8, .format = GraphSingle, .domain = DomainSphere });
    test_int(frame_status(world, tex)->state, LoadReady);
    test_bool(entry_of(world, tex)->single_channel, true);
    test_int(graph_of(world, tex)->domain, DomainSphere);
    test_int(graph_of(world, tex)->format, GraphSingle);

    ecs_fini(world);
}

void TextureGraph_shared_node(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t uv = ecs_new(world);
    ecs_entity_t math = ecs_new(world);
    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, uv, TexCoords, { .scale = 1 });
    ecs_set(world, math, TexMix, { .a = uv, .b = uv, .factor = uv });
    ecs_set(world, tex, TextureGraph, { .output = math, .width = 8 });
    test_int(frame_status(world, tex)->state, LoadReady);
    const box_texture_graph_t *graph = graph_of(world, tex);
    test_int(graph->node_count, 2);
    test_int(graph->nodes[1].inputs[0], 0);
    test_int(graph->nodes[1].inputs[1], 0);
    test_int(graph->nodes[1].inputs[2], 0);
    test_int(graph->nodes[1].inputs[3], -1);

    ecs_fini(world);
}

void TextureGraph_node_removed(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t tex, uv, constant, math;
    make_graph(world, &tex, &uv, &constant, &math);
    test_int(frame_status(world, tex)->revision, 1);

    ecs_log_set_level(-4);
    ecs_remove(world, constant, TexConstant);
    test_int(frame_status(world, tex)->state, LoadPending);
    ecs_progress(world, 0);
    test_failed(world, tex, "graph", "no node component");
    test_failed(world, tex, "constant", "graph");
    test_int(ecs_get(world, tex, TextureStatus)->revision, 1);
    test_assert(graph_of(world, tex)->node_count == 3);

    ecs_set(world, constant, TexConstant, { .value = { 1, 1, 1, 1 } });
    const TextureStatus *status = frame_status(world, tex);
    test_int(status->state, LoadReady);
    test_int(status->revision, 2);
    test_assert(status->error == NULL);

    ecs_fini(world);
}

void TextureGraph_node_deleted(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t tex, uv, constant, math;
    make_graph(world, &tex, &uv, &constant, &math);
    test_int(frame_status(world, tex)->revision, 1);

    ecs_log_set_level(-4);
    ecs_delete(world, constant);
    frame_status(world, tex);
    test_failed(world, tex, "graph", "missing node");
    test_failed(world, tex, "'math'", "input 'b'");

    ecs_set(world, math, TexMultiply, { .a = uv });
    const TextureStatus *status = frame_status(world, tex);
    test_int(status->state, LoadReady);
    test_int(graph_of(world, tex)->node_count, 2);

    ecs_fini(world);
}

void TextureGraph_output_deleted(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t tex, uv, constant, math;
    make_graph(world, &tex, &uv, &constant, &math);
    test_int(frame_status(world, tex)->revision, 1);

    ecs_log_set_level(-4);
    ecs_delete(world, math);
    frame_status(world, tex);
    test_failed(world, tex, "graph", "output is a missing node");

    ecs_fini(world);
}

void TextureGraph_error_no_output(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t tex = ecs_entity(world, { .name = "empty" });
    ecs_log_set_level(-4);
    ecs_set(world, tex, TextureGraph, { .width = 8 });
    frame_status(world, tex);
    test_failed(world, tex, "'empty'", "no output node");
    test_assert(ecs_get(world, tex, Texture) == NULL);

    ecs_fini(world);
}

void TextureGraph_error_no_node_component(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t plain = ecs_entity(world, { .name = "plain" });
    ecs_entity_t math = ecs_entity(world, { .name = "math" });
    ecs_entity_t tex = ecs_entity(world, { .name = "graph" });
    ecs_set(world, math, TexAdd, { .a = plain });
    ecs_set(world, tex, TextureGraph, { .output = math, .width = 8 });
    ecs_log_set_level(-4);
    test_int(frame_status(world, tex)->state, LoadPending);
    frame_status(world, tex);
    test_failed(world, tex, "'graph'", "node 'plain' has no node component");

    ecs_fini(world);
}

void TextureGraph_error_two_node_components(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t both = ecs_entity(world, { .name = "both" });
    ecs_entity_t tex = ecs_entity(world, { .name = "graph" });
    ecs_set(world, both, TexConstant, { .value = { 1, 1, 1, 1 } });
    ecs_set(world, both, TexCoords, { .scale = 1 });
    ecs_set(world, tex, TextureGraph, { .output = both, .width = 8 });
    ecs_log_set_level(-4);
    frame_status(world, tex);
    test_failed(world, tex, "'both'", "more than one node component");

    ecs_fini(world);
}

void TextureGraph_error_cycle(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t a = ecs_entity(world, { .name = "a" });
    ecs_entity_t b = ecs_entity(world, { .name = "b" });
    ecs_entity_t tex = ecs_entity(world, { .name = "graph" });
    ecs_set(world, a, TexAdd, { .a = b });
    ecs_set(world, b, TexAdd, { .b = a });
    ecs_set(world, tex, TextureGraph, { .output = a, .width = 8 });
    ecs_log_set_level(-4);
    frame_status(world, tex);
    test_failed(world, tex, "'graph'", "cycle");
    test_failed(world, tex, "node 'a'", "cycle");

    ecs_set(world, b, TexAdd, { .a = 0 });
    test_int(frame_status(world, tex)->state, LoadReady);
    test_int(graph_of(world, tex)->node_count, 2);

    ecs_fini(world);
}

void TextureGraph_error_self_cycle(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t a = ecs_entity(world, { .name = "a" });
    ecs_entity_t tex = ecs_entity(world, { .name = "graph" });
    ecs_set(world, a, TexAdd, { .a = a });
    ecs_set(world, tex, TextureGraph, { .output = a, .width = 8 });
    ecs_log_set_level(-4);
    frame_status(world, tex);
    test_failed(world, tex, "'graph'", "cycle");

    ecs_fini(world);
}

void TextureGraph_error_type_mismatch(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    test_assert(register_scalar(world) > 0);
    ecs_entity_t scalar = ecs_entity(world, { .name = "scalar" });
    ecs_entity_t split = ecs_entity(world, { .name = "split" });
    ecs_entity_t tex = ecs_entity(world, { .name = "graph" });
    set_scalar(world, scalar, 2, 0);
    ecs_set(world, split, TexSplit, { .input = scalar });
    ecs_set(world, tex, TextureGraph, { .output = split, .width = 8 });
    ecs_log_set_level(-4);
    frame_status(world, tex);
    test_failed(world, tex, "'graph'", "node 'scalar' outputs Scalar");
    test_failed(world, tex, "input 'input' of node 'split'", "expects Vector");

    ecs_entity_t uv = ecs_entity(world, { .name = "uv" });
    ecs_set(world, uv, TexCoords, { .scale = 1 });
    set_scalar(world, scalar, 2, uv);
    ecs_set(world, tex, TextureGraph, { .output = scalar, .width = 8 });
    frame_status(world, tex);
    test_failed(world, tex, "node 'uv' outputs Vector", "input 'in' of node 'scalar'");

    ecs_fini(world);
}

void TextureGraph_custom_kind(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    int32_t id = register_scalar(world);
    test_assert(id > kind_id(world, ecs_id(TexRemap)));
    ecs_entity_t c = ecs_lookup(world, "TestScalar");
    const TextureNodeKind *kind = ecs_get(world, c, TextureNodeKind);
    test_assert(kind != NULL);
    test_int(kind->id, id);
    test_int(kind->output, TexScalar);
    test_int(kind->input_count, 1);
    test_str(kind->inputs[0].name, "in");
    test_int(kind->inputs[0].type, TexScalar);
    test_bool(kind->animated, true);
    test_str(kind->function, "test_scalar");

    ecs_entity_t leaf = ecs_new(world);
    ecs_entity_t root = ecs_new(world);
    ecs_entity_t tex = ecs_new(world);
    set_scalar(world, leaf, 5, 0);
    set_scalar(world, root, 7, leaf);
    ecs_set(world, tex, TextureGraph, { .output = root, .width = 8, .format = GraphSingle });
    test_int(frame_status(world, tex)->state, LoadReady);
    const box_texture_graph_t *graph = graph_of(world, tex);
    test_int(graph->node_count, 2);
    test_int(graph->nodes[0].kind, id);
    test_int(graph->nodes[0].output, TexScalar);
    test_int(graph->nodes[0].inputs[0], -1);
    test_int(graph->nodes[1].inputs[0], 0);
    test_int(graph->nodes[0].param_size, 32);

    float v[4];
    ecs_os_memcpy(v, graph->params + graph->nodes[0].params, 4);
    test_flt(v[0], 5);
    ecs_os_memcpy(v, graph->params + graph->nodes[0].params + 16, 16);
    test_flt(v[0], 3);
    test_flt(v[1], 0);
    ecs_os_memcpy(v, graph->params + graph->nodes[1].params + 16, 16);
    test_flt(v[0], 0);

    ecs_fini(world);
}

void TextureGraph_register_replaces(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    int32_t id = register_scalar(world);
    ecs_entity_t node = ecs_new(world);
    ecs_entity_t tex = ecs_new(world);
    set_scalar(world, node, 1, 0);
    ecs_set(world, tex, TextureGraph, { .output = node, .width = 8 });
    test_int(frame_status(world, tex)->revision, 1);
    test_int(graph_of(world, tex)->nodes[0].param_size, 32);

    ecs_entity_t c = ecs_lookup(world, "TestScalar");
    int32_t again = box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = c,
        .output = TexScalar,
        .params = {{ "value", offsetof(TestScalar, value), 4, BOX_TEXTURE_PARAM_F32 }},
        .function = "test_scalar",
        .source = test_scalar_wgsl
    });
    test_int(again, id);
    test_int(ecs_get(world, c, TextureNodeKind)->input_count, 0);
    test_int(frame_status(world, tex)->revision, 2);
    test_int(graph_of(world, tex)->nodes[0].param_size, 16);

    ecs_fini(world);
}

void TextureGraph_register_invalid(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t c = ecs_component(world, {
        .entity = ecs_entity(world, { .name = "TestScalar" }),
        .type.size = ECS_SIZEOF(TestScalar),
        .type.alignment = ECS_ALIGNOF(TestScalar)
    });
    ecs_log_set_level(-4);
    test_int(box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = c,
        .params = {{ "value", 0, 6, BOX_TEXTURE_PARAM_F32 }},
        .function = "f",
        .source = "fn f() {}"
    }), 0);
    test_int(box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = c,
        .function = "f"
    }), 0);
    test_int(box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = c,
        .params = {
            { "a", 0, 16, BOX_TEXTURE_PARAM_F32 }, { "b", 0, 16, BOX_TEXTURE_PARAM_F32 },
            { "c", 0, 16, BOX_TEXTURE_PARAM_F32 }, { "d", 0, 16, BOX_TEXTURE_PARAM_F32 },
            { "e", 0, 4, BOX_TEXTURE_PARAM_F32 }
        },
        .function = "f",
        .source = "fn f() {}"
    }), 0);
    test_assert(ecs_get(world, c, TextureNodeKind) == NULL);

    ecs_fini(world);
}

void TextureGraph_with_path_error(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t node = ecs_new(world);
    ecs_set(world, node, TexConstant, { .value = { 1, 1, 1, 1 } });
    ecs_entity_t tex = ecs_entity(world, { .name = "both" });
    ecs_log_set_level(-4);
    ecs_set(world, tex, TexturePath, { .path = "test/assets/textures/gray.png" });
    ecs_set(world, tex, TextureGraph, { .output = node, .width = 8 });
    frame_status(world, tex);
    test_failed(world, tex, "'both'", "a Graph");
    test_failed(world, tex, "a Path", "a Graph");

    ecs_remove(world, tex, TexturePath);
    const TextureStatus *status = frame_status(world, tex);
    test_int(status->state, LoadReady);
    test_int(ecs_get(world, tex, Texture)->width, 8);
    test_assert(graph_of(world, tex)->node_count == 1);

    ecs_fini(world);
}

void TextureGraph_with_gen_error(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t node = ecs_new(world);
    ecs_set(world, node, TexConstant, { .value = { 1, 1, 1, 1 } });
    ecs_entity_t tex = ecs_entity(world, { .name = "both" });
    ecs_log_set_level(-4);
    ecs_set(world, tex, TextureGraph, { .output = node, .width = 8 });
    ecs_set(world, tex, TextureGen, { .width = 16 });
    frame_status(world, tex);
    test_failed(world, tex, "a Gen", "a Graph");

    ecs_remove(world, tex, TextureGraph);
    int32_t frames = 0;
    while (frame_status(world, tex)->state != LoadReady && frames < 100) {
        frames ++;
    }

    test_int(ecs_get(world, tex, TextureStatus)->state, LoadReady);
    test_int(ecs_get(world, tex, Texture)->width, 16);
    test_assert(entry_of(world, tex)->graph == NULL);

    ecs_fini(world);
}

void TextureGraph_remove(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t tex, uv, constant, math;
    make_graph(world, &tex, &uv, &constant, &math);
    test_int(frame_status(world, tex)->state, LoadReady);
    ecs_remove(world, tex, TextureGraph);
    test_assert(ecs_get(world, tex, Texture) == NULL);
    test_assert(ecs_get(world, tex, TextureStatus) == NULL);
    box_textures_t *t = box_textures_get(world);
    test_assert(box_texture_entry(t, tex) == NULL);

    ecs_set(world, constant, TexConstant, { .value = { 0, 0, 0, 0 } });
    ecs_progress(world, 0);
    test_assert(ecs_get(world, tex, TextureStatus) == NULL);

    ecs_fini(world);
}

void TextureGraph_two_graphs_share_node(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t tex, uv, constant, math;
    make_graph(world, &tex, &uv, &constant, &math);
    ecs_entity_t other = ecs_new(world);
    ecs_set(world, other, TextureGraph, { .output = constant, .width = 8 });
    ecs_progress(world, 0);
    test_int(ecs_get(world, tex, TextureStatus)->revision, 1);
    test_int(ecs_get(world, other, TextureStatus)->revision, 1);

    ecs_set(world, constant, TexConstant, { .value = { 0, 0, 0, 0 } });
    ecs_progress(world, 0);
    test_int(ecs_get(world, tex, TextureStatus)->revision, 2);
    test_int(ecs_get(world, other, TextureStatus)->revision, 2);

    ecs_fini(world);
}

void TextureGraph_null_backend_records(void) {
    // materials/textures
    box_render_null_t *null = NULL;
    ecs_world_t *world = world_null(&null);
    ecs_entity_t tex, uv, constant, math;
    make_graph(world, &tex, &uv, &constant, &math);
    ecs_progress(world, 0);
    box_render_sync(world);

    const box_texture_t *entry = entry_of(world, tex);
    test_assert(entry->handle != 0);
    test_bool(entry->graph_sent, true);
    test_int(null->texture_graphs, 1);
    test_int(null->texture_node_kinds, ecs_count(world, TextureNodeKind));

    const box_render_texture_graph_t *g = box_render_null_texture_graph(null, entry->handle);
    test_assert(g != NULL);
    test_int(g->width, 32);
    test_int(g->height, 16);
    test_int(g->node_count, 3);
    test_int(g->format, GraphColor);
    test_int(g->domain, DomainPlane);
    test_assert(g->structure_hash == entry->graph->structure_hash);
    test_assert(g->param_hash == entry->graph->param_hash);
    test_int(g->param_size, entry->graph->param_size);

    const box_render_texture_graph_node_t *nodes = box_render_texture_graph_nodes(g);
    test_int(nodes[2].output, TexVector);
    test_int(nodes[2].kind, kind_id(world, ecs_id(TexMultiply)));
    test_int(nodes[2].inputs[0], 0);
    test_int(nodes[2].inputs[1], 1);
    test_int(nodes[2].inputs[2], -1);
    test_int(nodes[2].inputs[3], -1);
    test_int(nodes[1].kind, kind_id(world, ecs_id(TexConstant)));
    float value[4];
    ecs_os_memcpy(value, box_render_texture_graph_params(g) + nodes[1].params, 16);
    test_flt(value[0], 0.25f);
    test_flt(value[2], 0.75f);

    const box_render_texture_node_kind_t *k = box_render_null_texture_node_kind(null,
        (uint32_t)kind_id(world, ecs_id(TexMultiply)));
    test_assert(k != NULL);
    test_int(k->output, TexAny);
    test_int(k->input_count, 2);
    test_int(k->param_size, 16);
    test_str(box_render_texture_node_kind_function(k), "box_tex_multiply");
    test_assert(strstr(box_render_texture_node_kind_source(k), "fn box_tex_multiply(") != NULL);
    test_int(k->passes, 1);

    k = box_render_null_texture_node_kind(null, (uint32_t)kind_id(world, ecs_id(TexBlur)));
    test_assert(k != NULL);
    test_int(k->passes, 2);
    test_str(box_render_texture_node_kind_function(k), "box_tex_blur");

    k = box_render_null_texture_node_kind(null, (uint32_t)kind_id(world, ecs_id(TexDistance)));
    test_assert(k != NULL);
    test_int(k->passes, BOX_TEX_DISTANCE_PASSES);
    test_str(box_render_texture_node_kind_function(k), "box_tex_distance");

    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(null->texture_graphs, 1);
    test_int(null->texture_node_kinds, ecs_count(world, TextureNodeKind));

    ecs_fini(world);
    box_render_null_free(null);
}

void TextureGraph_null_backend_remove(void) {
    // materials/textures
    box_render_null_t *null = NULL;
    ecs_world_t *world = world_null(&null);
    ecs_entity_t tex, uv, constant, math;
    make_graph(world, &tex, &uv, &constant, &math);
    ecs_progress(world, 0);
    box_render_sync(world);
    uint32_t handle = entry_of(world, tex)->handle;
    test_assert(box_render_null_texture_graph(null, handle) != NULL);

    ecs_delete(world, tex);
    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(null->texture_graph_destroys, 1);
    test_assert(box_render_null_texture_graph(null, handle) == NULL);

    ecs_fini(world);
    box_render_null_free(null);
}

void TextureGraph_null_backend_failed_keeps_graph(void) {
    // materials/textures
    box_render_null_t *null = NULL;
    ecs_world_t *world = world_null(&null);
    ecs_entity_t tex, uv, constant, math;
    make_graph(world, &tex, &uv, &constant, &math);
    ecs_progress(world, 0);
    box_render_sync(world);
    uint32_t handle = entry_of(world, tex)->handle;

    ecs_log_set_level(-4);
    ecs_set(world, math, TexMultiply, { .a = math });
    ecs_progress(world, 0);
    box_render_sync(world);
    test_failed(world, tex, "'graph'", "cycle");
    test_int(null->texture_graphs, 1);
    test_int(null->texture_graph_destroys, 0);
    test_assert(box_render_null_texture_graph(null, handle) != NULL);

    ecs_fini(world);
    box_render_null_free(null);
}

void TextureGraph_null_backend_restart(void) {
    // materials/textures
    box_render_null_t *null = NULL;
    ecs_world_t *world = world_null(&null);
    ecs_entity_t tex, uv, constant, math;
    make_graph(world, &tex, &uv, &constant, &math);
    ecs_progress(world, 0);
    box_render_sync(world);
    uint32_t handle = entry_of(world, tex)->handle;

    box_render_null_t *second = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(second);
    box_render_set_backend(world, &backend);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(second->texture_node_kinds, ecs_count(world, TextureNodeKind));
    test_int(second->texture_graphs, 1);
    test_assert(box_render_null_texture_graph(second, handle) != NULL);
    test_int(box_render_null_texture_graph(second, handle)->node_count, 3);

    ecs_fini(world);
    box_render_null_free(second);
    box_render_null_free(null);
}

void TextureGraph_custom_kind_sent(void) {
    // materials/textures
    box_render_null_t *null = NULL;
    ecs_world_t *world = world_null(&null);
    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(null->texture_node_kinds, 0);

    int32_t id = register_scalar(world);
    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(null->texture_node_kinds, 0);

    ecs_entity_t tex, uv, constant, math;
    make_graph(world, &tex, &uv, &constant, &math);
    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(null->texture_node_kinds, ecs_count(world, TextureNodeKind));
    const box_render_texture_node_kind_t *k = box_render_null_texture_node_kind(null,
        (uint32_t)id);
    test_assert(k != NULL);
    test_int(k->output, TexScalar);
    test_int(k->input_types[0], TexScalar);
    test_int(k->flags, BOX_TEXTURE_NODE_ANIMATED);
    test_str(box_render_texture_node_kind_function(k), "test_scalar");
    test_str(box_render_texture_node_kind_source(k), test_scalar_wgsl);

    ecs_fini(world);
    box_render_null_free(null);
}

/** Build a graph whose output is a new math node and get the compiled node of it.
 *
 * @param world The world
 * @param tex The texture entity
 * @param kind The component of the node, such as TexAdd
 * @param value The value of the component
 * @return The compiled node, the last
 */
static const box_texture_graph_node_t* math_node(
    ecs_world_t *world,
    ecs_entity_t tex,
    ecs_entity_t kind,
    const void *value)
{
    ecs_entity_t node = ecs_new(world);
    const ecs_type_info_t *ti = ecs_get_type_info(world, kind);
    ecs_set_id(world, node, kind, (size_t)ti->size, value);
    ecs_set(world, tex, TextureGraph, { .output = node, .width = 8 });
    test_int(frame_status(world, tex)->state, LoadReady);
    const box_texture_graph_t *graph = graph_of(world, tex);

    return &graph->nodes[graph->node_count - 1];
}

/** Read the types word of a compiled math node.
 *
 * @param world The world
 * @param tex The texture entity
 * @param node The compiled node
 * @return The word
 */
static uint32_t math_types(
    ecs_world_t *world,
    ecs_entity_t tex,
    const box_texture_graph_node_t *node)
{
    const box_texture_node_kind_t *kind = box_texture_node_kind(box_textures_get(world),
        node->kind);
    uint32_t result;
    test_assert(kind->types_offset >= 0);
    ecs_os_memcpy(&result, graph_of(world, tex)->params + node->params + kind->types_offset, 4);

    return result;
}

void TextureGraph_math_types(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t tex = ecs_entity(world, { .name = "graph" });
    ecs_entity_t uv = ecs_entity(world, { .name = "uv" });
    ecs_entity_t split = ecs_entity(world, { .name = "split" });
    ecs_set(world, uv, TexCoords, { .scale = 0 });
    ecs_set(world, split, TexSplit, { .input = uv, .channel = ChannelG });
    const box_texture_graph_node_t *node;

    node = math_node(world, tex, ecs_id(TexAdd), &(TexAdd){ .a = uv, .b = uv });
    test_int(node->output, TexVector);
    test_uint(math_types(world, tex, node), (1u << 4) | (1u << 5));

    node = math_node(world, tex, ecs_id(TexAdd), &(TexAdd){ .a = split,
        .b_value = { 1, 2, 3, 4 } });
    test_int(node->output, TexScalar);
    test_uint(math_types(world, tex, node), 1u);

    node = math_node(world, tex, ecs_id(TexMultiply), &(TexMultiply){ .a = split, .b = uv });
    test_int(node->output, TexVector);
    test_uint(math_types(world, tex, node), 1u | (1u << 5));

    node = math_node(world, tex, ecs_id(TexMix), &(TexMix){ .a = split, .b = split,
        .factor = uv });
    test_int(node->output, TexVector);
    test_uint(math_types(world, tex, node), 3u | (1u << 6));

    node = math_node(world, tex, ecs_id(TexClamp), &(TexClamp){ .input = split, .min = split,
        .max = split });
    test_int(node->output, TexScalar);
    test_uint(math_types(world, tex, node), 7u);

    node = math_node(world, tex, ecs_id(TexAbs), &(TexAbs){ .input = split });
    test_int(node->output, TexScalar);
    test_uint(math_types(world, tex, node), 1u);

    node = math_node(world, tex, ecs_id(TexSubtract), &(TexSubtract){
        .a_value = { 1, 1, 1, 1 } });
    test_int(node->output, TexVector);
    test_uint(math_types(world, tex, node), 0);

    node = math_node(world, tex, ecs_id(TexDot), &(TexDot){ .a = uv, .b = uv });
    test_int(node->output, TexScalar);

    node = math_node(world, tex, ecs_id(TexLength), &(TexLength){ .input = uv });
    test_int(node->output, TexScalar);

    node = math_node(world, tex, ecs_id(TexNormalize), &(TexNormalize){ .input = split });
    test_int(node->output, TexScalar);

    node = math_node(world, tex, ecs_id(TexCross), &(TexCross){ .a = split, .b = split });
    test_int(node->output, TexVector);

    ecs_fini(world);
}

void TextureGraph_math_remap_params(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t tex = ecs_new(world);
    ecs_entity_t uv = ecs_new(world);
    ecs_set(world, uv, TexCoords, { .scale = 0 });
    const box_texture_graph_node_t *node = math_node(world, tex, ecs_id(TexRemap), &(TexRemap){
        .input = uv, .from_min = -1, .from_max = 1, .to_min = 2, .to_max = 4, .clamp = true });
    float range[4];
    uint32_t clamp;
    test_int(node->param_size, 48);
    ecs_os_memcpy(range, graph_of(world, tex)->params + node->params, 16);
    ecs_os_memcpy(&clamp, graph_of(world, tex)->params + node->params + 16, 4);
    test_flt(range[0], -1);
    test_flt(range[1], 1);
    test_flt(range[2], 2);
    test_flt(range[3], 4);
    test_uint(clamp, 1);
    test_uint(math_types(world, tex, node), 1u << 4);

    node = math_node(world, tex, ecs_id(TexRemap), &(TexRemap){
        .input = uv, .from_min = -1, .from_max = 1, .to_min = 2, .to_max = 4 });
    ecs_os_memcpy(&clamp, graph_of(world, tex)->params + node->params + 16, 4);
    test_uint(clamp, 0);

    ecs_fini(world);
}

void TextureGraph_combine_rejects_vector(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t tex = ecs_entity(world, { .name = "graph" });
    ecs_entity_t uv = ecs_entity(world, { .name = "uv" });
    ecs_entity_t split = ecs_entity(world, { .name = "split" });
    ecs_entity_t math = ecs_entity(world, { .name = "math" });
    ecs_entity_t combine = ecs_entity(world, { .name = "combine" });
    ecs_set(world, uv, TexCoords, { .scale = 0 });
    ecs_set(world, split, TexSplit, { .input = uv });
    ecs_set(world, math, TexSin, { .input = split });
    ecs_set(world, combine, TexCombine, { .r = math, .g = split });
    ecs_set(world, tex, TextureGraph, { .output = combine, .width = 8 });
    test_int(frame_status(world, tex)->state, LoadReady);

    ecs_set(world, math, TexSin, { .input = uv });
    ecs_log_set_level(-4);
    frame_status(world, tex);
    test_failed(world, tex, "node 'math' outputs Vector", "input 'r' of node 'combine'");

    ecs_fini(world);
}

void TextureGraph_coord_kinds_sent(void) {
    // materials/textures
    box_render_null_t *null = NULL;
    ecs_world_t *world = world_null(&null);
    run_file(world, GRAPH_COORDS);
    ecs_progress(world, 0);
    box_render_sync(world);

    /* A coords input without a node is the domain coordinates, the others their constants */
    const box_render_texture_node_kind_t *k = box_render_null_texture_node_kind(null,
        (uint32_t)kind_id(world, ecs_id(TexWarp)));
    test_assert(k != NULL);
    test_int(k->coords_inputs, 1);
    k = box_render_null_texture_node_kind(null, (uint32_t)kind_id(world, ecs_id(TexTransform)));
    test_assert(k != NULL);
    test_int(k->coords_inputs, 1);
    k = box_render_null_texture_node_kind(null, (uint32_t)kind_id(world, ecs_id(TexMultiply)));
    test_assert(k != NULL);
    test_int(k->coords_inputs, 0);

    ecs_fini(world);
    box_render_null_free(null);
}

void TextureGraph_time_into_vector_fails(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t time = ecs_entity(world, { .name = "time" });
    ecs_entity_t split = ecs_entity(world, { .name = "split" });
    ecs_entity_t tex = ecs_entity(world, { .name = "graph" });
    ecs_set(world, time, TexTime, { .scale = 1 });
    ecs_set(world, split, TexSplit, { .input = time });
    ecs_set(world, tex, TextureGraph, { .output = split, .width = 8 });
    ecs_log_set_level(-4);
    frame_status(world, tex);
    ecs_log_set_level(-1);
    test_failed(world, tex, "node 'time' outputs Scalar", "input 'input' of node 'split'");

    ecs_fini(world);
}

void TextureGraph_coord_nodes_script(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    run_file(world, GRAPH_COORDS);
    ecs_entity_t tex = ecs_lookup(world, "graph_coords");
    ecs_entity_t uv = ecs_lookup(world, "graph_coords.uv");
    ecs_entity_t turned = ecs_lookup(world, "graph_coords.turned");
    ecs_entity_t warped = ecs_lookup(world, "graph_coords.warped");
    test_assert(tex && uv && turned && warped);
    test_assert(ecs_get(world, turned, TexTransform)->coords == uv);
    test_assert(ecs_get(world, warped, TexWarp)->coords == turned);

    const TextureStatus *status = frame_status(world, tex);
    test_int(status->state, LoadReady);
    test_assert(status->error == NULL);

    const box_texture_graph_t *graph = graph_of(world, tex);
    test_int(graph->node_count, 3);
    test_assert(graph->nodes[0].entity == uv);
    test_assert(graph->nodes[1].entity == turned);
    test_assert(graph->nodes[2].entity == warped);
    test_int(graph->nodes[1].kind, kind_id(world, ecs_id(TexTransform)));
    test_int(graph->nodes[2].kind, kind_id(world, ecs_id(TexWarp)));
    test_int(graph->nodes[1].inputs[0], 0);
    test_int(graph->nodes[1].inputs[1], -1);
    test_int(graph->nodes[2].inputs[0], 1);
    test_int(graph->nodes[2].inputs[1], -1);
    test_int(graph->nodes[2].inputs[2], -1);

    /* The transform: its scale, then the angle without a node */
    const uint8_t *p = graph->params + graph->nodes[1].params;
    float value;
    test_int(graph->nodes[1].param_size, 48 + 2 * 16);
    ecs_os_memcpy(&value, p + 32, ECS_SIZEOF(float));
    test_flt(value, 2);
    ecs_os_memcpy(&value, p + 48 + 16, ECS_SIZEOF(float));
    test_flt(value, 90);

    /* The warp: no parameters, then the offset and the amount without a node */
    p = graph->params + graph->nodes[2].params;
    test_int(graph->nodes[2].param_size, 3 * 16);
    ecs_os_memcpy(&value, p + 16, ECS_SIZEOF(float));
    test_flt(value, 0.7f);
    ecs_os_memcpy(&value, p + 32, ECS_SIZEOF(float));
    test_flt(value, 0.5f);

    ecs_fini(world);
}

void TextureGraph_cache_budget_packet(void) {
    // materials/textures
    box_render_null_t *null = NULL;
    ecs_world_t *world = world_null(&null);
    ecs_entity_t tex, uv, constant, math;
    make_graph(world, &tex, &uv, &constant, &math);
    ecs_progress(world, 0);
    box_render_sync(world);
    test_assert(null->last.texture_graph_budget == 0);

    ecs_singleton_set(world, TextureGraphCache, { .budget = 4096 });
    ecs_progress(world, 0);
    box_render_sync(world);
    test_assert(null->last.texture_graph_budget == 4096);

    ecs_fini(world);
    box_render_null_free(null);
}

void TextureGraph_ramp_too_many_keys(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t tex = ecs_entity(world, { .name = "graph" });
    ecs_entity_t ramp = ecs_entity(world, { .name = "ramp" });
    TexRamp *value = ecs_ensure(world, ramp, TexRamp);
    int32_t i;
    ecs_vec_init_if_t(&value->keys, TextureGenKey);
    for (i = 0; i <= BOX_TEXTURE_RAMP_KEYS; i ++) {
        *ecs_vec_append_t(NULL, &value->keys, TextureGenKey) = (TextureGenKey){
            (float)i / BOX_TEXTURE_RAMP_KEYS, {0, 0, 0}};
    }

    ecs_modified(world, ramp, TexRamp);
    ecs_set(world, tex, TextureGraph, { .output = ramp });
    frame_status(world, tex);
    test_failed(world, tex, "ramp", "33 elements in keys, more than 32");

    value = ecs_get_mut(world, ramp, TexRamp);
    ecs_vec_remove_last(&value->keys);
    ecs_modified(world, ramp, TexRamp);
    test_int(frame_status(world, tex)->state, LoadReady);

    ecs_fini(world);
}

void TextureGraph_curve_invalid(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t tex = ecs_entity(world, { .name = "graph" });
    ecs_entity_t curve = ecs_entity(world, { .name = "curve" });
    ecs_entity_t ramp = ecs_entity(world, { .name = "ramp" });
    ecs_set(world, curve, TexCurve, { .curve = {
        .keys = BOX_CURVE_KEYS({0.5f, 0}, {0.5f, 1}) } });
    ecs_set(world, ramp, TexRamp, { .input = curve });
    ecs_set(world, tex, TextureGraph, { .output = ramp });
    frame_status(world, tex);
    test_failed(world, tex, "'curve'", "key 1");

    ecs_fini(world);
}

void TextureGraph_array_register_invalid(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t c = ecs_component(world, {
        .entity = ecs_entity(world, { .name = "TestArray" }),
        .type.size = ECS_SIZEOF(TexRamp),
        .type.alignment = ECS_ALIGNOF(TexRamp)
    });
    ecs_log_set_level(-4);
    test_int(box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = c,
        .array = { "keys", offsetof(TexRamp, keys), 8, 0 },
        .function = "f",
        .source = "fn f() {}"
    }), 0);
    test_int(box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = c,
        .array = { "keys", offsetof(TexRamp, keys), 20, 4 },
        .function = "f",
        .source = "fn f() {}"
    }), 0);
    test_int(box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = c,
        .params = {
            { "a", 0, 16, BOX_TEXTURE_PARAM_F32 }, { "b", 0, 16, BOX_TEXTURE_PARAM_F32 },
            { "c", 0, 16, BOX_TEXTURE_PARAM_F32 }, { "d", 0, 16, BOX_TEXTURE_PARAM_F32 }
        },
        .array = { "keys", offsetof(TexRamp, keys), 8, 4 },
        .function = "f",
        .source = "fn f() {}"
    }), 0);
    ecs_log_set_level(-1);
    test_assert(box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = c,
        .params = {{ "a", 0, 4, BOX_TEXTURE_PARAM_F32 }},
        .array = { "keys", offsetof(TexRamp, keys), 8, 4 },
        .function = "f",
        .source = "fn f() {}"
    }) > 0);
    const TextureNodeKind *kind = ecs_get(world, c, TextureNodeKind);
    test_int(kind->array_header, 16);
    test_int(kind->param_size, 32);
    test_int(kind->array_max, 4);

    ecs_fini(world);
}

void TextureGraph_blocks_plane(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t tex = ecs_entity(world, { .name = "graph" });
    ecs_entity_t blocks = ecs_entity(world, { .name = "blocks" });
    ecs_set(world, blocks, TexBlocks, { .courses = 4, .per_course = 3, .gap = 0.02f });
    ecs_set(world, tex, TextureGraph, { .output = blocks, .width = 32, .height = 32 });
    const TextureStatus *status = frame_status(world, tex);
    test_int(status->state, LoadReady);
    test_assert(graph_of(world, tex)->node_count == 1);

    ecs_fini(world);
}

void TextureGraph_blocks_sphere_error(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t tex = ecs_entity(world, { .name = "graph" });
    ecs_entity_t blocks = ecs_entity(world, { .name = "blocks" });
    ecs_set(world, blocks, TexBlocks, { .courses = 4, .per_course = 3, .gap = 0.02f });
    ecs_log_set_level(-4);
    ecs_set(world, tex, TextureGraph, { .output = blocks, .width = 32, .height = 16,
        .domain = DomainSphere });
    frame_status(world, tex);
    test_failed(world, tex, "'blocks'", "DomainPlane");
    test_failed(world, tex, "box.texture.nodes.Blocks", "'graph'");

    ecs_set(world, tex, TextureGraph, { .output = blocks, .width = 32, .height = 16,
        .domain = DomainPlane });
    test_int(frame_status(world, tex)->state, LoadReady);

    ecs_fini(world);
}

void TextureGraph_noise_script(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    run_file(world, GRAPH_NOISE);
    ecs_entity_t tex = ecs_lookup(world, "clouds");
    ecs_entity_t warp = ecs_lookup(world, "clouds.warp");
    ecs_entity_t moved = ecs_lookup(world, "clouds.moved");
    ecs_entity_t noise = ecs_lookup(world, "clouds.noise");
    test_assert(tex && warp && moved && noise);
    const TexNoise *n = ecs_get(world, noise, TexNoise);
    test_assert(n != NULL);
    test_assert(n->coords == moved);
    test_assert(n->evolve == 0);
    test_int(n->octaves, 5);
    test_int(n->seed, 3);
    test_int(n->fractal, NoiseBillow);
    test_flt(n->lacunarity, 2.5f);

    test_int(frame_status(world, tex)->state, LoadReady);
    const box_texture_graph_t *graph = graph_of(world, tex);
    test_int(graph->node_count, 4);
    test_assert(graph->nodes[3].entity == noise);
    test_int(graph->nodes[3].output, TexScalar);
    test_int(graph->nodes[3].inputs[1], -1);
    int32_t i, warp_index = -1;
    for (i = 0; i < 3; i ++) {
        if (graph->nodes[i].entity == warp) {
            warp_index = i;
        }
    }

    test_assert(warp_index >= 0);
    test_int(graph->nodes[warp_index].output, TexVector);

    int32_t octaves, fractal;
    float frequency;
    const uint8_t *params = graph->params + graph->nodes[3].params;
    ecs_os_memcpy(&frequency, params, 4);
    ecs_os_memcpy(&octaves, params + 4, 4);
    ecs_os_memcpy(&fractal, params + 20, 4);
    test_flt(frequency, 6.0f);
    test_int(octaves, 5);
    test_int(fractal, NoiseBillow);
    test_int(graph->nodes[3].param_size, 32 + 2 * 16);

    ecs_fini(world);
}

/** Load the planet templates, declare a World and a Giant and run frames until the graphs that
 * sample the biome table are built.
 *
 * @param world The world
 */
static void planet_load(
    ecs_world_t *world)
{
    run_file(world, GRAPH_PLANET);
    test_int(ecs_script_run(world, "planets",
        "planet_graph.World earth(seed: 7, water: 0.6, temp: 0.5, bio: 0.8, size: 64)\n"
        "planet_graph.Giant giant(seed: 5, size: 64)\n", NULL), 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
}

/** Get the ready texture of an entity of the planets by path.
 *
 * @param world The world
 * @param path The path of the texture entity
 * @return The texture entity
 */
static ecs_entity_t planet_map(
    ecs_world_t *world,
    const char *path)
{
    ecs_entity_t e = ecs_lookup(world, path);
    test_assert(e != 0);
    const TextureStatus *status = ecs_get(world, e, TextureStatus);
    test_assert(status != NULL);
    if (status->state != LoadReady) {
        printf("%s: %s\n", path, status->error ? status->error : "not ready");
    }

    test_int(status->state, LoadReady);

    return e;
}

/** Get the index of the first node of a kind in a compiled graph.
 *
 * @param world The world
 * @param graph The graph
 * @param component The node component of the kind
 * @return The index, -1 when no node has the kind
 */
static int32_t planet_node(
    ecs_world_t *world,
    const box_texture_graph_t *graph,
    ecs_entity_t component)
{
    int32_t i, result = -1, id = kind_id(world, component);
    for (i = graph->node_count - 1; i >= 0; i --) {
        if (graph->nodes[i].kind == id) {
            result = i;
        }
    }

    return result;
}

/** Get the index of the node of an entity in a compiled graph.
 *
 * @param graph The graph
 * @param node The node entity
 * @return The index, -1 when the graph does not reach it
 */
static int32_t planet_entity(
    const box_texture_graph_t *graph,
    ecs_entity_t node)
{
    int32_t i, result = -1;
    for (i = 0; i < graph->node_count && result < 0; i ++) {
        if (graph->nodes[i].entity == node) {
            result = i;
        }
    }

    return result;
}

void TextureGraph_planet_script(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    planet_load(world);
    ecs_entity_t table = planet_map(world, "earth.table");
    ecs_entity_t albedo = planet_map(world, "earth.albedo");
    ecs_entity_t normals = planet_map(world, "earth.normals");
    ecs_entity_t clouds = planet_map(world, "earth.clouds");
    ecs_entity_t giant = planet_map(world, "giant.albedo");
    ecs_entity_t bands = planet_map(world, "giant.bands");
    ecs_entity_t relief = ecs_lookup(world, "earth.relief");
    test_assert(relief != 0);

    const box_texture_graph_t *g = graph_of(world, table);
    test_int(g->domain, DomainPlane);
    test_int(g->width, 32);
    test_int(g->height, 32);
    test_assert(planet_node(world, g, ecs_id(TexCurve)) >= 0);

    g = graph_of(world, albedo);
    test_int(g->domain, DomainSphere);
    test_int(g->width, 64);
    test_int(g->height, 32);
    test_int(g->format, GraphColor);
    test_assert(g->rate == 0);
    int32_t lut = planet_node(world, g, ecs_id(TexLut));
    test_assert(lut >= 0);
    test_assert(g->nodes[lut].texture >= 0);
    test_assert(g->textures[g->nodes[lut].texture].entity == table);
    test_assert(planet_node(world, g, ecs_id(TexSlope)) >= 0);
    test_assert(planet_node(world, g, ecs_id(TexBlur)) >= 0);
    test_assert(planet_node(world, g, ecs_id(TexWarp)) >= 0);
    test_assert(planet_node(world, g, ecs_id(TexTime)) < 0);
    test_assert(planet_entity(g, relief) >= 0);

    g = graph_of(world, normals);
    test_int(g->domain, DomainSphere);
    test_int(g->format, GraphLinear);
    test_int(g->nodes[g->node_count - 1].kind, kind_id(world, ecs_id(TexNormal)));
    test_assert(planet_entity(g, relief) >= 0);

    g = graph_of(world, clouds);
    test_int(g->domain, DomainSphere);
    test_flt(g->rate, 3);
    int32_t time = planet_node(world, g, ecs_id(TexTime));
    test_assert(time >= 0);
    int32_t i, evolving = 0, noise_id = kind_id(world, ecs_id(TexNoise));
    for (i = 0; i < g->node_count; i ++) {
        if (g->nodes[i].kind == noise_id && g->nodes[i].inputs[1] == time) {
            evolving ++;
        }
    }

    test_int(evolving, 1);
    test_assert(planet_node(world, g, ecs_id(TexCurve)) >= 0);

    g = graph_of(world, bands);
    test_int(g->domain, DomainSphere);
    test_assert(g->rate == 0);
    test_assert(planet_node(world, g, ecs_id(TexTime)) < 0);
    test_assert(planet_node(world, g, ecs_id(TexCells)) >= 0);
    test_assert(planet_node(world, g, ecs_id(TexRamp)) >= 0);

    g = graph_of(world, giant);
    test_int(g->domain, DomainSphere);
    test_flt(g->rate, 12);
    test_assert(planet_node(world, g, ecs_id(TexTime)) >= 0);
    test_assert(planet_node(world, g, ecs_id(TexTransform)) >= 0);
    int32_t image = planet_node(world, g, ecs_id(TexImage));
    test_assert(image >= 0);
    test_assert(g->nodes[image].texture >= 0);
    test_assert(g->textures[g->nodes[image].texture].entity == bands);

    ecs_fini(world);
}

/** Load the nebula template, declare a Nebula and run frames until its graph is built.
 *
 * @param world The world
 */
static void nebula_load(
    ecs_world_t *world)
{
    run_file(world, GRAPH_NEBULA);
    test_int(ecs_script_run(world, "nebula",
        "nebula_graph.Nebula sky(seed: 5, size: 64)\n", NULL), 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
}

void TextureGraph_nebula_script(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    nebula_load(world);
    const box_texture_graph_t *g = graph_of(world, planet_map(world, "sky.neb"));
    test_int(g->domain, DomainSphere);
    test_int(g->format, GraphHdr);
    test_int(g->width, 64);
    test_int(g->height, 32);
    test_assert(g->rate == 0);
    test_assert(planet_node(world, g, ecs_id(TexTime)) < 0);
    test_assert(planet_node(world, g, ecs_id(TexWarp)) >= 0);
    test_assert(planet_node(world, g, ecs_id(TexConstant)) >= 0);
    test_assert(planet_node(world, g, ecs_id(TexSmoothstep)) >= 0);
    test_assert(planet_node(world, g, ecs_id(TexCoords)) >= 0);
    test_assert(planet_node(world, g, ecs_id(TexSplit)) >= 0);
    test_int(g->nodes[g->node_count - 1].kind, kind_id(world, ecs_id(TexAdd)));

    const box_texture_graph_t *h = graph_of(world, planet_map(world, "sky.hero"));
    test_int(h->domain, DomainSphere);
    test_int(h->format, GraphHdr);
    test_int(h->width, 64);
    test_int(h->height, 40);
    test_assert(h->rate == 0);
    test_assert(planet_node(world, h, ecs_id(TexTime)) < 0);
    test_assert(planet_node(world, h, ecs_id(TexFlow)) >= 0);
    test_assert(planet_node(world, h, ecs_id(TexTransmittance)) >= 0);
    test_assert(planet_node(world, h, ecs_id(TexGradient)) >= 0);
    test_assert(planet_node(world, h, ecs_id(TexCross)) >= 0);
    test_assert(planet_node(world, h, ecs_id(TexDot)) >= 0);
    test_assert(planet_node(world, h, ecs_id(TexPower)) >= 0);
    test_assert(planet_node(world, h, ecs_id(TexCells)) >= 0);
    test_int(h->nodes[h->node_count - 1].kind, kind_id(world, ecs_id(TexMultiply)));

    ecs_fini(world);
}

void TextureGraph_nebula_hero_region(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    nebula_load(world);

    /* The hero patch of the default span of 48 degrees is centered on longitude -pi / 2 and
     * the equator, 30 degrees high, while the faint gas covers the whole sphere */
    const float pw = 48.0f * (float)GLM_PI / 180.0f, ph = pw * 0.625f;
    const box_texture_graph_t *h = graph_of(world, planet_map(world, "sky.hero"));
    test_flt(h->region[0], -0.5f * (float)GLM_PI - 0.5f * pw);
    test_flt(h->region[1], -0.5f * (float)GLM_PI + 0.5f * pw);
    test_flt(h->region[2], -0.5f * ph);
    test_flt(h->region[3], 0.5f * ph);

    const box_texture_graph_t *g = graph_of(world, planet_map(world, "sky.neb"));
    test_flt(g->region[0], 0);
    test_flt(g->region[1], 2.0f * (float)GLM_PI);
    test_flt(g->region[2], -0.5f * (float)GLM_PI);
    test_flt(g->region[3], 0.5f * (float)GLM_PI);

    ecs_fini(world);
}

void TextureGraph_script_member_default(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    run_file(world, GRAPH_DEFAULTS);
    ecs_entity_t uv = ecs_lookup(world, "defaults.uv");
    ecs_entity_t time = ecs_lookup(world, "defaults.time");
    ecs_entity_t moved = ecs_lookup(world, "defaults.moved");
    ecs_entity_t noise = ecs_lookup(world, "defaults.noise");
    ecs_entity_t cells = ecs_lookup(world, "defaults.cells");
    ecs_entity_t normal = ecs_lookup(world, "defaults.normal");
    ecs_entity_t slope = ecs_lookup(world, "defaults.slope");
    ecs_entity_t gradient = ecs_lookup(world, "defaults.gradient");
    test_assert(uv && time && moved && noise && cells && normal && slope && gradient);

    test_flt(ecs_get(world, uv, TexCoords)->scale, 1);
    test_flt(ecs_get(world, time, TexTime)->scale, 1);
    test_flt(ecs_get(world, time, TexTime)->offset, 3);
    const TexTransform *transform = ecs_get(world, moved, TexTransform);
    test_assert(transform->coords == uv);
    test_flt(transform->scale[0], 1);
    test_flt(transform->scale[1], 1);
    test_flt(transform->scale[2], 1);
    const TexNoise *n = ecs_get(world, noise, TexNoise);
    test_int(n->seed, 2);
    test_flt(n->frequency, 4);
    test_flt(n->lacunarity, 2);
    test_flt(n->gain, 0.5f);
    test_flt(n->offset, 1);
    const TexCells *c = ecs_get(world, cells, TexCells);
    test_int(c->seed, 4);
    test_int(c->count, 64);
    test_flt(c->jitter, 1);
    test_flt(c->edge, 0.25f);
    test_flt(ecs_get(world, normal, TexNormal)->strength, 1);
    test_flt(ecs_get(world, slope, TexSlope)->strength, 1);
    test_flt(ecs_get(world, gradient, TexGradient)->strength, 1);

    ecs_fini(world);
}

void TextureGraph_region_default_whole_sphere(void) {
    // materials/textures
    const float pi = (float)GLM_PI;
    ecs_world_t *world = world_new();
    ecs_entity_t tex, uv, constant, math;
    make_graph(world, &tex, &uv, &constant, &math);
    test_int(frame_status(world, tex)->revision, 1);
    const box_texture_graph_t *g = graph_of(world, tex);
    test_flt(g->region[0], 0);
    test_flt(g->region[1], 0);
    test_flt(g->region[2], 0);
    test_flt(g->region[3], 0);

    ecs_set(world, tex, TextureGraph, {
        .output = math, .width = 32, .height = 16, .domain = DomainSphere });
    test_int(frame_status(world, tex)->revision, 2);
    g = graph_of(world, tex);
    test_flt(g->region[0], 0);
    test_flt(g->region[1], 2 * pi);
    test_flt(g->region[2], -pi / 2);
    test_flt(g->region[3], pi / 2);

    /* The full range spelled out is the default */
    ecs_set(world, tex, TextureGraph, {
        .output = math, .width = 32, .height = 16, .domain = DomainSphere,
        .longitude_start = 0, .longitude_end = 2 * pi,
        .latitude_start = -pi / 2, .latitude_end = pi / 2 });
    test_int(frame_status(world, tex)->revision, 2);

    /* Equal ranges anywhere are the whole of them */
    ecs_set(world, tex, TextureGraph, {
        .output = math, .width = 32, .height = 16, .domain = DomainSphere,
        .longitude_start = 1, .longitude_end = 1,
        .latitude_start = 0.5f, .latitude_end = 0.5f });
    test_int(frame_status(world, tex)->revision, 2);

    /* A longitude range is at most a turn, the latitudes stop at the poles */
    ecs_set(world, tex, TextureGraph, {
        .output = math, .width = 32, .height = 16, .domain = DomainSphere,
        .longitude_start = 1, .longitude_end = 10,
        .latitude_start = -3, .latitude_end = 0.25f });
    test_int(frame_status(world, tex)->revision, 3);
    g = graph_of(world, tex);
    test_flt(g->region[0], 1);
    test_flt(g->region[1], 1 + 2 * pi);
    test_flt(g->region[2], -pi / 2);
    test_flt(g->region[3], 0.25f);

    ecs_fini(world);
}

/** A Vector node on the time or the density of a TexRipples fails the graph, as on any scalar
 * input, and so does DomainSphere; a TexTime on time and a scalar on density build */
void TextureGraph_ripples_wrong_inputs(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t uv = ecs_entity(world, { .name = "uv" });
    ecs_entity_t time = ecs_entity(world, { .name = "time" });
    ecs_entity_t rain = ecs_entity(world, { .name = "rain" });
    ecs_entity_t ripples = ecs_entity(world, { .name = "ripples" });
    ecs_entity_t tex = ecs_entity(world, { .name = "graph" });
    ecs_set(world, uv, TexCoords, { .scale = 1 });
    ecs_set(world, time, TexTime, { .scale = 1 });
    ecs_set(world, rain, TexTime, { .scale = 0, .offset = 0.3f });
    ecs_set(world, ripples, TexRipples, { .count = 16, .speed = 1, .lifetime = 1,
        .width = 0.15f, .time = uv, .density_value = 1 });
    ecs_set(world, tex, TextureGraph, { .output = ripples, .width = 16 });
    ecs_log_set_level(-4);
    frame_status(world, tex);
    test_failed(world, tex, "node 'uv' outputs Vector", "input 'time' of node 'ripples'");

    ecs_set(world, ripples, TexRipples, { .count = 16, .speed = 1, .lifetime = 1,
        .width = 0.15f, .time = time, .density = uv });
    frame_status(world, tex);
    test_failed(world, tex, "node 'uv' outputs Vector", "input 'density' of node 'ripples'");

    ecs_set(world, ripples, TexRipples, { .count = 16, .speed = 1, .lifetime = 1,
        .width = 0.15f, .coords = time, .time = time, .density = rain });
    frame_status(world, tex);
    test_failed(world, tex, "node 'time' outputs Scalar", "input 'coords' of node 'ripples'");

    ecs_set(world, ripples, TexRipples, { .count = 16, .speed = 1, .lifetime = 1,
        .width = 0.15f, .time = time, .density = rain });
    ecs_set(world, tex, TextureGraph, { .output = ripples, .width = 32, .height = 16,
        .domain = DomainSphere });
    frame_status(world, tex);
    test_failed(world, tex, "'ripples'", "DomainPlane");
    ecs_log_set_level(-1);

    ecs_set(world, tex, TextureGraph, { .output = ripples, .width = 16, .rate = 30 });
    test_int(frame_status(world, tex)->state, LoadReady);
    const box_texture_graph_t *graph = graph_of(world, tex);
    test_int(graph->node_count, 3);
    test_int(graph->nodes[2].kind, kind_id(world, ecs_id(TexRipples)));
    test_assert(graph->nodes[2].inputs[0] == -1);
    test_assert(graph->nodes[2].inputs[1] >= 0);
    test_assert(graph->nodes[2].inputs[2] >= 0);
    test_flt(graph->rate, 30);

    ecs_fini(world);
}

/** The rain script: two layers whose normal is a TexNormal of an animated TexRipples, at
 * density 1 and 0.3, build and the ripples read their clock from a TexTime */
void TextureGraph_ripples_script(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    run_file(world, GRAPH_RIPPLES);
    ecs_entity_t heavy = ecs_lookup(world, "rain.heavy_ripples");
    ecs_entity_t light = ecs_lookup(world, "rain.light_ripples");
    ecs_entity_t node = ecs_lookup(world, "rain.light_ripples.ripples");
    ecs_entity_t time = ecs_lookup(world, "rain.light_ripples.time");
    ecs_entity_t layer = ecs_lookup(world, "rain.light");
    test_assert(heavy && light && node && time && layer);

    const TexRipples *r = ecs_get(world, node, TexRipples);
    test_assert(r != NULL);
    test_assert(r->time == time);
    test_assert(r->density == 0);
    test_flt(r->density_value, 0.3f);
    test_int(r->count, 256);
    test_flt(r->speed, 0.8f);
    test_flt(r->width, 0.15f);
    test_int(r->seed, 5);
    test_flt(ecs_get(world, ecs_lookup(world, "rain.heavy_ripples.ripples"),
        TexRipples)->density_value, 1);

    const PbrTextures *textures = ecs_get(world, layer, PbrTextures);
    test_assert(textures != NULL);
    test_assert(textures->normal == light);
    test_assert(ecs_get(world, layer, TextureLayer) != NULL);

    test_int(frame_status(world, heavy)->state, LoadReady);
    test_int(frame_status(world, light)->state, LoadReady);
    const box_texture_graph_t *graph = graph_of(world, light);
    test_int(graph->node_count, 3);
    test_int(graph->nodes[1].kind, kind_id(world, ecs_id(TexRipples)));
    test_int(graph->nodes[2].kind, kind_id(world, ecs_id(TexNormal)));
    test_flt(graph->rate, 30);
    test_bool(graph->interpolate, true);

    ecs_fini(world);
}

void TextureGraph_cpu_eval(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t tex = ecs_entity(world, { .name = "cpu_graph" });
    ecs_entity_t constant = ecs_entity(world, { .name = "cpu_constant" });
    ecs_entity_t sum = ecs_entity(world, { .name = "cpu_sum" });
    ecs_entity_t split = ecs_entity(world, { .name = "cpu_split" });
    ecs_entity_t ramp = ecs_entity(world, { .name = "cpu_ramp" });
    ecs_set(world, constant, TexConstant, { .value = {0.1f, 0.2f, 0.3f, 0.4f} });
    ecs_set(world, sum, TexAdd, { .a = constant, .b_value = {0.3f, 0.3f, 0.3f, 0.3f} });
    ecs_set(world, split, TexSplit, { .input = sum, .channel = ChannelR });
    ecs_set(world, ramp, TexRamp, { .input = split,
        .keys = BOX_VEC_VIEW(TextureGenKey, {0, {0, 0, 0}}, {1, {255, 0, 255}}) });
    ecs_set(world, tex, TextureGraph, { .output = ramp, .width = 4, .height = 2 });
    test_int(frame_status(world, tex)->state, LoadReady);

    box_textures_t *t = box_textures_get(world);
    const box_texture_graph_t *graph = graph_of(world, tex);
    box_texture_cpu_step_t *steps = NULL;
    test_assert(box_texture_graph_cpu_steps(t, graph, &steps) == NULL);
    box_texture_cpu_output_t outputs[2] = {
        { .node = graph->node_count - 1, .format = GraphColor },
        { .node = graph->node_count - 2, .format = GraphSingle }
    };
    test_assert(box_texture_graph_cpu_eval(graph, steps, outputs, 2) == NULL);
    int32_t i;
    for (i = 0; i < 8; i ++) {
        test_int(outputs[0].pixels[i * 4], 102);
        test_int(outputs[0].pixels[i * 4 + 1], 0);
        test_int(outputs[0].pixels[i * 4 + 2], 102);
        test_int(outputs[0].pixels[i * 4 + 3], 255);
        test_int(outputs[1].pixels[i], 102);
    }

    ecs_os_free(outputs[0].pixels);
    ecs_os_free(outputs[1].pixels);
    ecs_os_free(steps);
    ecs_fini(world);
}

void TextureGraph_cpu_only_kind_fails(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t tex = ecs_entity(world, { .name = "cpu_only" });
    ecs_entity_t palette = ecs_entity(world, { .name = "cpu_only_palette" });
    ecs_set(world, palette, TexPalette, { .tones = 2 });
    ecs_set(world, tex, TextureGraph, { .output = palette, .width = 4 });
    frame_status(world, tex);
    test_failed(world, tex, "cpu_only_palette", "evaluated on the CPU only");
    test_assert(ecs_get(world, ecs_id(TexPalette), TextureNodeKind) == NULL);
    ecs_fini(world);
}

void TextureGraph_cpu_rescale(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    box_textures_t *t = box_textures_get(world);
    const box_texture_node_kind_t *kind = box_graph_kind_of(&t->node_kinds, ecs_id(TexRescale));
    test_assert(kind != NULL && kind->cpu != NULL);
    double input[4] = { 2, 4, 3, 6 }, out[4];
    uint8_t params[16] = {0};
    box_texture_cpu_node_t node = {
        .width = 2, .height = 2, .params = params, .param_size = kind->param_size,
        .inputs = { input }, .channels = { 1 }, .out = out, .out_channels = 1
    };
    test_assert(kind->cpu(&node) == NULL);
    test_flt(out[0], 0);
    test_flt(out[1], 0.5);
    test_flt(out[2], 0.25);
    test_flt(out[3], 1);

    double flat[4] = { 1, 1, 1, 1 };
    node.inputs[0] = flat;
    test_assert(kind->cpu(&node) == NULL);
    test_flt(out[0], 0.5);
    test_flt(out[3], 0.5);
    ecs_fini(world);
}

void TextureGraph_cpu_blocks_match_gen(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    ecs_entity_t tex = ecs_entity(world, { .name = "cpu_blocks" });
    ecs_entity_t blocks = ecs_entity(world, { .name = "cpu_blocks_node" });
    ecs_set(world, blocks, TexBlocks, { .courses = 6, .per_course = 5, .gap = 0.02f,
        .jitter = 0.4f, .stagger = 0.3f, .softness = -1, .tones = 3,
        .tone_order = GenToneChecker, .seed = 3, .layer_seed = 52 });
    ecs_set(world, tex, TextureGraph, { .output = blocks, .width = 64, .height = 32,
        .format = GraphLinear });
    test_int(frame_status(world, tex)->state, LoadReady);

    const box_texture_graph_t *graph = graph_of(world, tex);
    box_texture_cpu_step_t *steps = NULL;
    test_assert(box_texture_graph_cpu_steps(box_textures_get(world), graph, &steps) == NULL);
    box_texture_cpu_output_t output = { .node = graph->node_count - 1, .format = GraphLinear };
    test_assert(box_texture_graph_cpu_eval(graph, steps, &output, 1) == NULL);

    TextureGenLayer layer = { .kind = GenBlocks, .seed = 52, .tones = 3,
        .tone_order = GenToneChecker, .courses = 6, .per_course = 5, .gap = 0.02f,
        .jitter = 0.4f, .stagger = 0.3f };
    float value[64 * 32], id[64 * 32];
    int32_t tone[64 * 32], i;
    box_texture_gen_pattern(&layer, 3, 64, 32, value, id, tone);
    for (i = 0; i < 64 * 32; i ++) {
        test_int(output.pixels[i * 4], box_texture_cpu_byte(value[i]));
        test_int(output.pixels[i * 4 + 1], box_texture_cpu_byte(id[i]));
        test_int(output.pixels[i * 4 + 2], box_texture_cpu_byte(tone[i] / 2.0));
    }

    ecs_os_free(output.pixels);
    ecs_os_free(steps);
    ecs_fini(world);
}

void TextureGraph_cpu_rubble_values(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    box_textures_t *t = box_textures_get(world);
    int32_t w = 128, h = 64, i, stone = 0, mortar = 0;
    double *out = ecs_os_malloc_n(double, w * h * 4);
    double *local = ecs_os_malloc_n(double, w * h * 4);
    TexRubble rubble = { .courses = 5, .per_course = 4, .course_variation = 0.4f,
        .length_variation = 0.6f, .split = 0.3f, .merge = 0.2f, .gap = 0.03f,
        .radius = 0.015f, .seed = 3 };
    test_assert(box_texture_cpu_node_eval(world, t, ecs_id(TexRubble), &rubble, NULL, NULL,
        w, h, out) == NULL);
    rubble.output = RubbleLocal;
    test_assert(box_texture_cpu_node_eval(world, t, ecs_id(TexRubble), &rubble, NULL, NULL,
        w, h, local) == NULL);
    for (i = 0; i < w * h; i ++) {
        const double *v = &out[i * 4], *l = &local[i * 4];
        test_assert(v[0] > -0.05 && v[0] < 0.5);
        test_assert(v[1] >= 0 && v[1] < 1);
        test_assert(v[2] >= 0 && v[2] <= 1);
        test_assert(v[3] >= 0 && v[3] < 1);
        test_assert(l[0] >= 0 && l[0] <= 1);
        test_assert(l[1] >= 0 && l[1] <= 1);
        test_assert(l[2] >= 0 && l[2] <= 1);
        test_assert(l[3] >= 0 && l[3] <= 1);
        if (v[0] > 1.0 / w) {
            test_assert(v[2] == 1);
            test_assert(l[2] > 0 && l[3] > 0);
            test_assert(v[0] <= 0.5 * l[2] + 1e-9 && v[0] <= 0.5 * l[3] + 1e-9);
            stone ++;
        } else if (v[0] < -1.0 / w) {
            test_assert(v[2] == 0);
            mortar ++;
        }
    }

    test_assert(stone > w * h / 4);
    test_assert(mortar > w * h / 50);
    ecs_os_free(out);
    ecs_os_free(local);
    ecs_fini(world);
}

void TextureGraph_cpu_rubble_deterministic(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    box_textures_t *t = box_textures_get(world);
    int32_t w = 64, h = 64, i, differ = 0;
    double *a = ecs_os_malloc_n(double, w * h * 4);
    double *b = ecs_os_malloc_n(double, w * h * 4);
    TexRubble rubble = { .courses = 6, .per_course = 4, .course_variation = 0.5f,
        .length_variation = 0.5f, .split = 0.4f, .merge = 0.2f, .gap = 0.01f,
        .radius = 0.01f, .seed = 7 };
    test_assert(box_texture_cpu_node_eval(world, t, ecs_id(TexRubble), &rubble, NULL, NULL,
        w, h, a) == NULL);
    test_assert(box_texture_cpu_node_eval(world, t, ecs_id(TexRubble), &rubble, NULL, NULL,
        w, h, b) == NULL);
    test_assert(memcmp(a, b, w * h * 4 * ECS_SIZEOF(double)) == 0);

    rubble.seed = 8;
    test_assert(box_texture_cpu_node_eval(world, t, ecs_id(TexRubble), &rubble, NULL, NULL,
        w, h, b) == NULL);
    for (i = 0; i < w * h; i ++) {
        differ += a[i * 4 + 1] != b[i * 4 + 1];
    }

    test_assert(differ > w * h / 2);
    ecs_os_free(a);
    ecs_os_free(b);
    ecs_fini(world);
}

void TextureGraph_cpu_rubble_tiles(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    box_textures_t *t = box_textures_get(world);
    int32_t w = 96, h = 64, x, y, d, pairs = 0;
    double *out = ecs_os_malloc_n(double, w * h * 4);
    double *shifted = ecs_os_malloc_n(double, w * h * 4);
    double *coords = ecs_os_malloc_n(double, w * h * 4);
    double worst = 0;
    TexRubble rubble = { .courses = 5, .per_course = 3, .course_variation = 0.6f,
        .length_variation = 0.8f, .split = 0.5f, .merge = 0.3f, .gap = 0.012f,
        .radius = 0.01f, .seed = 12 };
    test_assert(box_texture_cpu_node_eval(world, t, ecs_id(TexRubble), &rubble, NULL, NULL,
        w, h, out) == NULL);
    for (y = 0; y < h; y ++) {
        for (x = 0; x < w; x ++) {
            for (d = 0; d < 2; d ++) {
                int32_t nx = d == 0 ? (x + 1) % w : x;
                int32_t ny = d == 1 ? (y + 1) % h : y;
                const double *a = &out[(y * w + x) * 4], *b = &out[(ny * w + nx) * 4];
                double delta = a[0] > b[0] ? a[0] - b[0] : b[0] - a[0];
                worst = delta > worst ? delta : worst;
                if (a[0] > 1.5 / w && b[0] > 1.5 / w) {
                    test_assert(a[1] == b[1]);
                    test_assert(a[3] == b[3]);
                    pairs ++;
                }
            }

            double *c = &coords[(y * w + x) * 4];
            c[0] = (x + 0.5) / w + 1.0;
            c[1] = (y + 0.5) / h - 2.0;
            c[2] = 0;
            c[3] = 1;
        }
    }

    test_assert(pairs > w * h / 2);
    test_assert(worst < 2.0 / w + 0.012 + 0.01);
    for (x = 0; x < w; x ++) {
        test_assert(out[x * 4] < 0);
        test_assert(out[((h - 1) * w + x) * 4] < 0);
    }

    const double *inputs[1] = { coords };
    test_assert(box_texture_cpu_node_eval(world, t, ecs_id(TexRubble), &rubble, inputs,
        (int32_t[]){ 4 }, w, h, shifted) == NULL);
    for (x = 0; x < w * h; x ++) {
        test_assert(shifted[x * 4 + 1] == out[x * 4 + 1]);
        test_assert(fabs(shifted[x * 4] - out[x * 4]) < 1e-9);
    }

    ecs_os_free(out);
    ecs_os_free(shifted);
    ecs_os_free(coords);
    ecs_fini(world);
}

void TextureGraph_cpu_rubble_split_merge(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    box_textures_t *t = box_textures_get(world);
    int32_t w = 128, h = 128, x, y, i, j, plain = 0, split = 0;
    double *out = ecs_os_malloc_n(double, w * h * 4);
    double ids[512];
    TexRubble rubble = { .courses = 6, .per_course = 4, .length_variation = 0.5f,
        .merge = 1, .gap = 0.01f, .seed = 5 };
    test_assert(box_texture_cpu_node_eval(world, t, ecs_id(TexRubble), &rubble, NULL, NULL,
        w, h, out) == NULL);
    for (y = 0; y < h; y ++) {
        double id = -1;
        for (x = 0; x < w; x ++) {
            const double *v = &out[(y * w + x) * 4];
            if (v[2] == 1) {
                test_assert(id < 0 || id == v[1]);
                id = v[1];
            }
        }
    }

    rubble.merge = 0;
    for (j = 0; j < 2; j ++) {
        int32_t n = 0;
        rubble.split = j ? 1.0f : 0.0f;
        test_assert(box_texture_cpu_node_eval(world, t, ecs_id(TexRubble), &rubble, NULL,
            NULL, w, h, out) == NULL);
        for (i = 0; i < w * h; i ++) {
            int32_t k;
            for (k = 0; k < n && ids[k] != out[i * 4 + 1]; k ++) { }
            if (k == n) {
                test_assert(n < 512);
                ids[n ++] = out[i * 4 + 1];
            }
        }

        if (j) {
            split = n;
        } else {
            plain = n;
        }
    }

    test_int(plain, 24);
    test_int(split, 96);
    ecs_os_free(out);
    ecs_fini(world);
}

void TextureGraph_cpu_hash(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    box_textures_t *t = box_textures_get(world);
    int32_t n = 64 * 64, i, c, k, bins[4][10] = {{0}};
    double *in = ecs_os_malloc_n(double, n);
    double *out = ecs_os_malloc_n(double, n * 4);
    double *again = ecs_os_malloc_n(double, n * 4);
    double mean[4] = {0}, cross = 0;
    for (i = 0; i < n; i ++) {
        in[i] = (double)i / n;
    }

    const double *inputs[1] = { in };
    test_assert(box_texture_cpu_node_eval(world, t, ecs_id(TexHash), &(TexHash){ .seed = 1 },
        inputs, (int32_t[]){ 1 }, 64, 64, out) == NULL);
    test_assert(box_texture_cpu_node_eval(world, t, ecs_id(TexHash), &(TexHash){ .seed = 1 },
        inputs, (int32_t[]){ 1 }, 64, 64, again) == NULL);
    test_assert(memcmp(out, again, n * 4 * ECS_SIZEOF(double)) == 0);
    for (i = 0; i < n; i ++) {
        for (c = 0; c < 4; c ++) {
            double v = out[i * 4 + c];
            test_assert(v >= 0 && v < 1);
            mean[c] += v / n;
            bins[c][(int32_t)(v * 10)] ++;
        }

        cross += (out[i * 4] - 0.5) * (out[i * 4 + 1] - 0.5) / n;
    }

    for (c = 0; c < 4; c ++) {
        test_assert(fabs(mean[c] - 0.5) < 0.02);
        for (k = 0; k < 10; k ++) {
            test_assert(bins[c][k] > n / 10 - n / 40 && bins[c][k] < n / 10 + n / 40);
        }
    }

    test_assert(fabs(cross) < 0.01);

    test_assert(box_texture_cpu_node_eval(world, t, ecs_id(TexHash), &(TexHash){ .seed = 2 },
        inputs, (int32_t[]){ 1 }, 64, 64, again) == NULL);
    int32_t same = 0;
    for (i = 0; i < n * 4; i ++) {
        same += out[i] == again[i];
    }

    test_assert(same < n / 100);

    double *constant = ecs_os_malloc_n(double, 4);
    test_assert(box_texture_cpu_node_eval(world, t, ecs_id(TexHash), &(TexHash){ .seed = 1,
        .input_value = {(float)in[5], 0, 0, 0} }, NULL, NULL, 1, 1, constant) == NULL);
    test_assert(constant[0] != out[20] || constant[1] != out[21]);
    test_assert(box_texture_cpu_node_eval(world, t, ecs_id(TexHash), &(TexHash){ .seed = 1,
        .input_value = {-0.0f, 0, 0, 0} }, NULL, NULL, 1, 1, again) == NULL);
    test_assert(box_texture_cpu_node_eval(world, t, ecs_id(TexHash), &(TexHash){ .seed = 1 },
        NULL, NULL, 1, 1, constant) == NULL);
    test_assert(memcmp(constant, again, 4 * ECS_SIZEOF(double)) == 0);

    ecs_os_free(constant);
    ecs_os_free(in);
    ecs_os_free(out);
    ecs_os_free(again);
    ecs_fini(world);
}

void TextureGraph_cpu_curvature(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    box_textures_t *t = box_textures_get(world);
    int32_t w = 128, x, y, s;
    double *height = ecs_os_malloc_n(double, w * w);
    double *out = ecs_os_malloc_n(double, w * w * 4);
    const double *inputs[1] = { height };
    for (s = 0; s < 2; s ++) {
        double a = s ? -2.0 : 2.0;
        for (y = 0; y < w; y ++) {
            for (x = 0; x < w; x ++) {
                double dx = x - 64, dy = y - 64;
                height[y * w + x] = a * (dx * dx + dy * dy);
            }
        }

        test_assert(box_texture_cpu_node_eval(world, t, ecs_id(TexCurvature),
            &(TexCurvature){ .strength = 1, .radius = 16 }, inputs, (int32_t[]){ 1 }, w, w,
            out) == NULL);
        for (y = 48; y < 80; y ++) {
            for (x = 48; x < 80; x ++) {
                const double *v = &out[(y * w + x) * 4];
                test_assert(fabs(v[s ? 0 : 1] - 0.5) < 0.01);
                test_flt(v[s ? 1 : 0], 0);
                test_assert(fabs(v[2] - (s ? 0.25 : 0.75)) < 0.005);
                test_flt(v[3], 1);
            }
        }
    }

    for (y = 0; y < w; y ++) {
        for (x = 0; x < w; x ++) {
            height[y * w + x] = sin(2 * 3.14159265358979 * 2 * x / w) * 0.1;
        }
    }

    test_assert(box_texture_cpu_node_eval(world, t, ecs_id(TexCurvature),
        &(TexCurvature){ .strength = 1000, .radius = 8 }, inputs, (int32_t[]){ 1 }, w, w,
        out) == NULL);
    for (y = 0; y < w; y ++) {
        test_assert(fabs(out[(y * w) * 4 + 2] - out[(y * w + w / 2) * 4 + 2]) < 1e-9);
        test_assert(out[(y * w + w / 8) * 4] > 0.01 && out[(y * w + w / 8) * 4] < 1);
        test_flt(out[(y * w + w / 8) * 4 + 1], 0);
        test_assert(out[(y * w + 3 * w / 8) * 4 + 1] > 0.01);
        test_flt(out[(y * w + 3 * w / 8) * 4], 0);
    }

    test_assert(box_texture_cpu_node_eval(world, t, ecs_id(TexCurvature),
        &(TexCurvature){ .strength = 4, .radius = 8 }, NULL, NULL, 4, 4, out) == NULL);
    for (x = 0; x < 16; x ++) {
        test_flt(out[x * 4], 0);
        test_flt(out[x * 4 + 1], 0);
        test_flt(out[x * 4 + 2], 0.5);
    }

    ecs_os_free(height);
    ecs_os_free(out);
    ecs_fini(world);
}

void TextureGraph_stone_nodes_script(void) {
    // materials/textures
    ecs_world_t *world = world_new();
    run_file(world, GRAPH_STONE);
    ecs_entity_t rubble = ecs_lookup(world, "stone.rubble");
    ecs_entity_t hash = ecs_lookup(world, "stone.tint");
    ecs_entity_t curvature = ecs_lookup(world, "stone.wear");
    test_assert(rubble && hash && curvature);
    const TexRubble *r = ecs_get(world, rubble, TexRubble);
    test_int(r->courses, 7);
    test_int(r->per_course, 4);
    test_flt(r->split, 0.3f);
    test_int(r->output, RubbleLocal);
    test_int(ecs_get(world, hash, TexHash)->seed, 4);
    test_flt(ecs_get(world, curvature, TexCurvature)->strength, 40);
    test_flt(ecs_get(world, curvature, TexCurvature)->radius, 1);

    ecs_entity_t tex = ecs_lookup(world, "stone.albedo");
    test_int(frame_status(world, tex)->state, LoadReady);
    ecs_fini(world);
}
