/**
 * @file terrain/query_script.c
 * @brief The script functions of the queries of a Terrain: height, normal_x/y/z, slope, mask,
 * material, material_weight, deficit, resident and known, which a reactive script evaluates again
 * once a point is resident, palette and ray_hit, and ready and scene_ready, which a task awaits
 * until a rectangle is resident.
 */

#include "tileset.h"
#include "../std/std.h"

/** Read the terrain and the coordinates of a script call.
 *
 * @param argv The arguments: the terrain, x and z
 * @param terrain Receives the terrain
 * @param x Receives x
 * @param z Receives z
 */
static void box_terrain_fn_args(
    const ecs_value_t *argv,
    ecs_entity_t *terrain,
    double *x,
    double *z)
{
    *terrain = *(const ecs_entity_t*)argv[0].ptr;
    *x = *(const double*)argv[1].ptr;
    *z = *(const double*)argv[2].ptr;
}

/** Report what a call of a reactive script reads: the Terrain, and where the point is not
 * resident at query_spacing the status of the query tiles, after watching the point, so the
 * script evaluates the call again once it is.
 *
 * @param ctx The function context
 * @param terrain The terrain
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
 * @param around Whether the call reads the heights a spacing around the point as well
 */
static void box_terrain_fn_read(
    const ecs_function_ctx_t *ctx,
    ecs_entity_t terrain,
    double x,
    double z,
    bool around)
{
    double pad = around ? box_terrain_query_step(ctx->world, terrain) : 0.0;
    bool alive = terrain && ecs_is_alive(ctx->world, terrain);
    if (alive) {
        ecs_function_read(ctx, terrain, ecs_id(Terrain));
    }

    if (alive && !box_terrain_resident(ctx->world, terrain, x - pad, z - pad, x + pad, z + pad)) {
        box_terrain_watch(ctx->world, terrain, x, z, pad);
        ecs_function_read(ctx, terrain, ecs_id(TerrainQueryStatus));
    }
}

/** box.terrain.height(terrain, x, z): the height, 0 where not known.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the value
 */
static void box_terrain_fn_height(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t terrain;
    double x, z;
    float h = 0.0f;
    (void)argc;
    box_terrain_fn_args(argv, &terrain, &x, &z);
    box_terrain_fn_read(ctx, terrain, x, z, false);
    box_terrain_height(ctx->world, terrain, x, z, &h);
    *(double*)result->ptr = (double)h;
}

/** Get a component of the normal for a script call.
 *
 * @param ctx The function context
 * @param argv The arguments
 * @param axis The component
 * @return The component, of an up normal where not known
 */
static double box_terrain_fn_normal_axis(
    const ecs_function_ctx_t *ctx,
    const ecs_value_t *argv,
    int32_t axis)
{
    ecs_entity_t terrain;
    double x, z;
    vec3 n;
    box_terrain_fn_args(argv, &terrain, &x, &z);
    box_terrain_fn_read(ctx, terrain, x, z, true);
    box_terrain_normal(ctx->world, terrain, x, z, n);

    return (double)n[axis];
}

/** box.terrain.normal_x(terrain, x, z): x of the normal.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the value
 */
static void box_terrain_fn_normal_x(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    *(double*)result->ptr = box_terrain_fn_normal_axis(ctx, argv, 0);
}

/** box.terrain.normal_y(terrain, x, z): y of the normal, 1 where not known.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the value
 */
static void box_terrain_fn_normal_y(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    *(double*)result->ptr = box_terrain_fn_normal_axis(ctx, argv, 1);
}

/** box.terrain.normal_z(terrain, x, z): z of the normal.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the value
 */
static void box_terrain_fn_normal_z(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    *(double*)result->ptr = box_terrain_fn_normal_axis(ctx, argv, 2);
}

/** box.terrain.slope(terrain, x, z): the slope in radians, 0 where not known.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the value
 */
static void box_terrain_fn_slope(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t terrain;
    double x, z;
    float v = 0.0f;
    (void)argc;
    box_terrain_fn_args(argv, &terrain, &x, &z);
    box_terrain_fn_read(ctx, terrain, x, z, true);
    box_terrain_slope(ctx->world, terrain, x, z, &v);
    *(double*)result->ptr = (double)v;
}

/** box.terrain.mask(terrain, x, z, channel): a channel of the masks, 0 where not known or for
 * a channel outside 0..3.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the value
 */
static void box_terrain_fn_mask(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t terrain;
    double x, z;
    vec4 v;
    int32_t c = *(const int32_t*)argv[3].ptr;
    (void)argc;
    box_terrain_fn_args(argv, &terrain, &x, &z);
    box_terrain_fn_read(ctx, terrain, x, z, false);
    box_terrain_mask(ctx->world, terrain, x, z, v);
    *(double*)result->ptr = c >= 0 && c < 4 ? (double)v[c] : 0.0;
}

/** Report what a call of a reactive script that reads the materials reads, as
 * box_terrain_fn_read, and ask for the materials of the terrain.
 *
 * @param ctx The function context
 * @param terrain The terrain
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
 * @param materials Receives the materials
 * @param weights Receives their weights
 */
static void box_terrain_fn_materials(
    const ecs_function_ctx_t *ctx,
    ecs_entity_t terrain,
    double x,
    double z,
    ecs_entity_t materials[4],
    float weights[4])
{
    box_terrain_material(ctx->world, terrain, x, z, materials, weights);
    box_terrain_fn_read(ctx, terrain, x, z, false);
}

/** box.terrain.material(terrain, x, z): the material that weighs the most, 0 where not known.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the entity
 */
static void box_terrain_fn_material(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t terrain, m[4];
    double x, z;
    float w[4];
    (void)argc;
    box_terrain_fn_args(argv, &terrain, &x, &z);
    box_terrain_fn_materials(ctx, terrain, x, z, m, w);
    *(ecs_entity_t*)result->ptr = m[0];
}

/** box.terrain.material_weight(terrain, x, z, material): the weight of a material, 0 where it
 * does not draw or is not known.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the value
 */
static void box_terrain_fn_material_weight(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t terrain, m[4], material = *(const ecs_entity_t*)argv[3].ptr;
    double x, z, sum = 0.0;
    float w[4];
    int32_t i;
    (void)argc;
    box_terrain_fn_args(argv, &terrain, &x, &z);
    box_terrain_fn_materials(ctx, terrain, x, z, m, w);
    for (i = 0; i < 4; i ++) {
        sum += material && m[i] == material ? (double)w[i] : 0.0;
    }

    *(double*)result->ptr = sum;
}

/** box.terrain.deficit(terrain, x, z): the largest deficit of the cell at a point, 0 where not
 * known.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the value
 */
static void box_terrain_fn_deficit(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t terrain;
    double x, z;
    float d = 0.0f;
    (void)argc;
    box_terrain_fn_args(argv, &terrain, &x, &z);
    box_terrain_deficit(ctx->world, terrain, x, z, &d);
    box_terrain_fn_read(ctx, terrain, x, z, false);
    *(double*)result->ptr = (double)d;
}

/** box.terrain.palette(terrain): the materials of the slices of the palette of a terrain with a
 * biome, in the order of the slices, without free slices.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The terrain
 * @param result Receives the materials
 */
static void box_terrain_fn_palette(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t terrain = *(const ecs_entity_t*)argv[0].ptr;
    ecs_vec_t *out = result->ptr;
    int32_t i;
    const TerrainPalette *p = NULL;
    (void)argc;
    if (terrain && ecs_is_alive(ctx->world, terrain)) {
        ecs_function_read(ctx, terrain, ecs_id(Terrain));
        ecs_function_read(ctx, terrain, ecs_id(TerrainPalette));
        p = ecs_get(ctx->world, terrain, TerrainPalette);
    }

    for (i = 0; p && i < p->count; i ++) {
        if (p->materials[i]) {
            ecs_vec_append_t(NULL, out, ecs_entity_t)[0] = p->materials[i];
        }
    }
}

/** box.terrain.resident(terrain, x, z): whether the point is resident at query_spacing.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the answer
 */
static void box_terrain_fn_resident(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t terrain;
    double x, z;
    (void)argc;
    box_terrain_fn_args(argv, &terrain, &x, &z);
    *(bool*)result->ptr = box_terrain_resident(ctx->world, terrain, x, z, x, z);
    if (terrain && ecs_is_alive(ctx->world, terrain)) {
        ecs_function_read(ctx, terrain, ecs_id(Terrain));
        ecs_function_read(ctx, terrain, ecs_id(TerrainQueryStatus));
    }
}

/** box.terrain.known(terrain, x, z): whether the height at the point is known at any level.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the answer
 */
static void box_terrain_fn_known(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t terrain;
    double x, z;
    (void)argc;
    box_terrain_fn_args(argv, &terrain, &x, &z);
    box_terrain_fn_read(ctx, terrain, x, z, false);
    *(bool*)result->ptr = box_terrain_height(ctx->world, terrain, x, z, NULL);
}

/** Register a script function of the queries that takes a terrain, x and z.
 *
 * @param world The world
 * @param module The module entity
 * @param name Name of the function
 * @param type Return type
 * @param extra Type of a fourth parameter after z (a channel or a material), 0 for none
 * @param callback The function
 */
static void box_terrain_query_function(
    ecs_world_t *world,
    ecs_entity_t module,
    const char *name,
    ecs_entity_t type,
    ecs_entity_t extra,
    ecs_function_callback_t callback)
{
    ecs_function_desc_t desc = {
        .name = name,
        .parent = module,
        .return_type = type,
        .params = {
            { "terrain", ecs_id(ecs_entity_t) },
            { "x", ecs_id(ecs_f64_t) },
            { "z", ecs_id(ecs_f64_t) }
        },
        .callback = callback,
        .reactive = true
    };
    if (extra) {
        desc.params[3] = (ecs_script_parameter_t){
            extra == ecs_id(ecs_entity_t) ? "material" : "channel", extra };
    }

    ecs_function_init(world, &desc);
}

/** Resolve the await of a script once the terrains are done.
 *
 * @param world The world
 * @param resident Whether they are resident
 * @param ctx The box_terrain_future_t
 */
static void box_terrain_fn_ready_done(
    ecs_world_t *world,
    bool resident,
    void *ctx)
{
    box_terrain_future_t *f = ctx;
    int32_t i;
    for (i = 0; f->list && i < ecs_vec_count(f->list); i ++) {
        if (*ecs_vec_get_t(f->list, box_terrain_future_t*, i) == f) {
            ecs_vec_remove_t(f->list, box_terrain_future_t*, i);
            break;
        }
    }

    if (f->future) {
        if (!ecs_is_fini(world)) {
            ecs_script_future_resolve(f->future, &(ecs_value_t){
                .type = ecs_id(ecs_bool_t), .ptr = &resident });
        }

        ecs_script_future_release(f->future);
    }

    ecs_os_free(f);
}

/** Start the await of a script.
 *
 * @param ctx The function context, whose ctx is the list of the awaits in flight
 * @param future The future
 * @return The await
 */
static box_terrain_future_t* box_terrain_fn_future(
    const ecs_function_ctx_t *ctx,
    ecs_script_future_t *future)
{
    box_terrain_future_t *result = ecs_os_calloc_t(box_terrain_future_t);
    result->future = future;
    result->list = ctx->ctx;
    *ecs_vec_append_t(NULL, result->list, box_terrain_future_t*) = result;

    return result;
}

/** Read the rectangle of a call of box.terrain.ready or box.terrain.scene_ready.
 *
 * @param argv The arguments: an entity, x0, z0, x1 and z1
 * @param out Receives the rectangle
 */
static void box_terrain_fn_rect(
    const ecs_value_t *argv,
    double out[4])
{
    int32_t i;
    for (i = 0; i < 4; i ++) {
        out[i] = *(const double*)argv[i + 1].ptr;
    }
}

/** box.terrain.ready(terrain, x0, z0, x1, z1): await until the rectangle is resident at
 * query_spacing, true once it is, false when the terrain loses its Terrain.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param future The future
 */
static void box_terrain_fn_ready(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_script_future_t *future)
{
    double r[4];
    (void)argc;
    box_terrain_fn_rect(argv, r);
    box_terrain_await(ctx->world, *(const ecs_entity_t*)argv[0].ptr, r[0], r[1], r[2], r[3],
        box_terrain_fn_ready_done, box_terrain_fn_future(ctx, future));
}

/** box.terrain.scene_ready(entity, x0, z0, x1, z1): await until every terrain of the scene of
 * the entity is resident over the rectangle of the world, false when one loses its Terrain.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param future The future
 */
static void box_terrain_fn_scene_ready(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_script_future_t *future)
{
    double r[4];
    ecs_entity_t e = *(const ecs_entity_t*)argv[0].ptr;
    (void)argc;
    box_terrain_fn_rect(argv, r);
    box_terrain_scene_await(ctx->world, box_view_scene_of(ctx->world, e), r[0], r[1], r[2],
        r[3], box_terrain_fn_ready_done, box_terrain_fn_future(ctx, future));
}

/** Forget the future of a cancelled await of a script.
 *
 * @param ctx The function context, whose ctx is the list of the awaits in flight
 * @param future The cancelled future
 */
static void box_terrain_fn_ready_cancel(
    const ecs_function_ctx_t *ctx,
    ecs_script_future_t *future)
{
    ecs_vec_t *list = ctx->ctx;
    int32_t i;
    for (i = 0; i < ecs_vec_count(list); i ++) {
        box_terrain_future_t *f = *ecs_vec_get_t(list, box_terrain_future_t*, i);
        if (f->future == future) {
            ecs_script_future_release(future);
            f->future = NULL;
            break;
        }
    }
}

/** Register an async script function of the queries that takes an entity and a rectangle.
 *
 * @param world The world
 * @param module The module entity
 * @param ctx The list of the awaits in flight
 * @param name Name of the function
 * @param callback The function
 */
static void box_terrain_query_await_function(
    ecs_world_t *world,
    ecs_entity_t module,
    ecs_vec_t *ctx,
    const char *name,
    ecs_async_function_callback_t callback)
{
    ecs_async_function(world, {
        .name = name,
        .parent = module,
        .return_type = ecs_id(ecs_bool_t),
        .params = {
            { "entity", ecs_id(ecs_entity_t) },
            { "x0", ecs_id(ecs_f64_t) },
            { "z0", ecs_id(ecs_f64_t) },
            { "x1", ecs_id(ecs_f64_t) },
            { "z1", ecs_id(ecs_f64_t) }
        },
        .callback = callback,
        .cancel = box_terrain_fn_ready_cancel,
        .ctx = ctx
    });
}

/** box.terrain.ray_hit(terrain, origin, dir): where a ray first hits the resident heights of a
 * terrain, x and z in the frame of the terrain, the world y and 1, or all 0 without a hit.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The terrain, the origin and the direction of the ray in the world
 * @param result Receives the hit
 */
static void box_terrain_fn_ray_hit(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t terrain = *(const ecs_entity_t*)argv[0].ptr;
    const float *origin = argv[1].ptr, *dir = argv[2].ptr;
    float *out = result->ptr, d = 0.0f, len = glm_vec3_norm(ECS_CONST_CAST(float*, dir));
    double frame[3];
    (void)argc;
    glm_vec4_zero(out);
    if (terrain && ecs_is_alive(ctx->world, terrain) && ecs_has(ctx->world, terrain, Terrain) &&
        len > 0.0f && box_terrain_entity_ray(ctx->world, terrain, origin, dir, &d))
    {
        box_terrain_origin(ctx->world, terrain, frame);
        out[0] = (float)((double)origin[0] + (double)(dir[0] / len * d) - frame[0]);
        out[1] = (float)((double)origin[2] + (double)(dir[2] / len * d) - frame[2]);
        out[2] = origin[1] + dir[1] / len * d;
        out[3] = 1.0f;
    }
}

void box_terrain_query_script_import(
    ecs_world_t *world,
    ecs_entity_t module)
{
    ecs_vec_t *futures = box_terrain_query_futures(world);
    box_terrain_query_function(world, module, "height", ecs_id(ecs_f64_t), 0,
        box_terrain_fn_height);
    box_terrain_query_function(world, module, "normal_x", ecs_id(ecs_f64_t), 0,
        box_terrain_fn_normal_x);
    box_terrain_query_function(world, module, "normal_y", ecs_id(ecs_f64_t), 0,
        box_terrain_fn_normal_y);
    box_terrain_query_function(world, module, "normal_z", ecs_id(ecs_f64_t), 0,
        box_terrain_fn_normal_z);
    box_terrain_query_function(world, module, "slope", ecs_id(ecs_f64_t), 0,
        box_terrain_fn_slope);
    box_terrain_query_function(world, module, "mask", ecs_id(ecs_f64_t), ecs_id(ecs_i32_t),
        box_terrain_fn_mask);
    box_terrain_query_function(world, module, "material", ecs_id(ecs_entity_t), 0,
        box_terrain_fn_material);
    box_terrain_query_function(world, module, "material_weight", ecs_id(ecs_f64_t),
        ecs_id(ecs_entity_t), box_terrain_fn_material_weight);
    box_terrain_query_function(world, module, "deficit", ecs_id(ecs_f64_t), 0,
        box_terrain_fn_deficit);
    ecs_function(world, {
        .name = "palette",
        .parent = module,
        .return_type = flecs_script_vector_type(world, ecs_id(ecs_entity_t)),
        .params = {{ "terrain", ecs_id(ecs_entity_t) }},
        .callback = box_terrain_fn_palette,
        .reactive = true
    });
    box_terrain_query_function(world, module, "resident", ecs_id(ecs_bool_t), 0,
        box_terrain_fn_resident);
    box_terrain_query_function(world, module, "known", ecs_id(ecs_bool_t), 0,
        box_terrain_fn_known);
    ecs_function(world, {
        .name = "ray_hit",
        .parent = module,
        .return_type = ecs_id(vec4),
        .params = {
            { "terrain", ecs_id(ecs_entity_t) },
            { "origin", ecs_id(vec3) },
            { "dir", ecs_id(vec3) }
        },
        .callback = box_terrain_fn_ray_hit
    });
    box_terrain_query_await_function(world, module, futures, "ready", box_terrain_fn_ready);
    box_terrain_query_await_function(world, module, futures, "scene_ready",
        box_terrain_fn_scene_ready);
}
