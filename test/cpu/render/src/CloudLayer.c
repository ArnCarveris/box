/**
 * @file CloudLayer.c
 * @brief Tests for CloudLayer: its defaults, the coverage remap and the layers the views of a
 * packet carry for the sky pass.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "render.h"
#include "draw.h"
#include <box_render_null.h>
#include "atmosphere.h"
#include "shadows.h"

/** A single channel image the layers read, loaded so the null backend has it */

/** Seconds of a frame */
#define DT (1.0f / 60.0f)

/** Create a world that renders with the null backend, with a scene root that has the default
 * Atmosphere and a view whose camera is in it.
 *
 * @param null Receives the backend
 * @param scene Receives the scene
 * @param camera Receives the camera
 * @return The world
 */
static ecs_world_t* cloud_world(
    box_render_null_t **null,
    ecs_entity_t *scene,
    ecs_entity_t *camera)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(*null);
    box_render_set_backend(world, &backend);
    *scene = ecs_new(world);
    ecs_add(world, *scene, Scene);
    ecs_add(world, *scene, Atmosphere);
    *camera = ecs_new_w_pair(world, EcsChildOf, *scene);
    ecs_set(world, *camera, Position, {0, 2, 10});
    ecs_set(world, *camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_entity(world, { .name = "view" });
    ecs_add(world, view, View);
    ecs_get_mut(world, view, View)->camera = *camera;
    ecs_modified(world, view, View);

    return world;
}

/** Run a frame of DT seconds and get the only view of the packet the backend received.
 *
 * @param world The world
 * @param null The backend
 * @param time The total time, advanced by the frame
 * @return The view
 */
static const box_render_view_t* cloud_frame(
    ecs_world_t *world,
    box_render_null_t *null,
    double *time)
{
    ecs_progress(world, DT);
    box_render_sync(world);
    *time += (double)DT;
    test_int(ecs_vec_count(&null->last.views), 1);

    return ecs_vec_first(&null->last.views);
}

/** Create a single channel pixel texture and run a frame so the backend has it.
 *
 * @param world The world
 * @param null The backend
 * @param time The total time, advanced by the frames
 * @return The texture entity
 */
static ecs_entity_t cloud_texture(
    ecs_world_t *world,
    box_render_null_t *null,
    double *time)
{
    ecs_entity_t result = ecs_new(world);
    TexturePixels *p = ecs_ensure(world, result, TexturePixels);
    int32_t i;
    p->width = 4;
    p->height = 4;
    p->single_channel = true;
    p->pixels = ecs_os_malloc_n(uint8_t, 16);
    for (i = 0; i < 16; i ++) {
        p->pixels[i] = (uint8_t)(i * 16);
    }

    ecs_modified(world, result, TexturePixels);
    cloud_frame(world, null, time);

    test_assert(box_textures_handle(box_textures_get(world), result) != 0);

    return result;
}

/** Add a layer with a texture at an altitude to an entity of a scene.
 *
 * @param world The world
 * @param scene The scene
 * @param texture The texture
 * @param altitude World Y of the layer
 * @return The entity of the layer
 */
static ecs_entity_t cloud_layer(
    ecs_world_t *world,
    ecs_entity_t scene,
    ecs_entity_t texture,
    float altitude)
{
    ecs_entity_t result = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_add(world, result, CloudLayer);
    CloudLayer *c = ecs_get_mut(world, result, CloudLayer);
    c->texture = texture;
    c->altitude = altitude;
    ecs_modified(world, result, CloudLayer);

    return result;
}

void CloudLayer_packet_view_layer(void) {
    // atmosphere/clouds
    box_render_null_t *null;
    ecs_entity_t scene, camera;
    double time = 0;
    ecs_world_t *world = cloud_world(&null, &scene, &camera);
    ecs_entity_t tex = cloud_texture(world, null, &time);
    ecs_entity_t e = cloud_layer(world, scene, tex, 1200);
    CloudLayer *c = ecs_get_mut(world, e, CloudLayer);
    c->size = 500;
    c->threshold = 0.4f;
    c->softness = 0.1f;
    c->density = 0.8f;
    c->tint = (rgb){255, 0, 0};
    ecs_modified(world, e, CloudLayer);

    const box_render_view_t *v = cloud_frame(world, null, &time);
    test_int(v->atmos.cloud_count, 1);
    const box_render_cloud_layer_t *l = &v->atmos.clouds[0];
    test_uint(l->texture, box_textures_handle(box_textures_get(world), tex));
    test_uint(l->entity, e);
    test_flt(l->inv_size, 1.0f / 500.0f);
    test_flt(l->altitude, 1200.0f);
    test_flt(l->height, 1198.0f);
    test_flt(l->threshold, 0.4f);
    test_flt(l->softness, 0.1f);
    test_flt(l->density, 0.8f);
    test_flt(l->tint[0], 1.0f);
    test_flt(l->tint[1], 0.0f);
    test_flt(l->origin[0], 0.0f);
    test_assert(fabsf(l->origin[1] - 10.0f / 500.0f) < 1e-6f);

    /* A view that does not render the atmosphere has no clouds */
    ecs_entity_t view = ecs_lookup(world, "view");
    ecs_get_mut(world, view, View)->lighting.atmosphere = false;
    ecs_modified(world, view, View);
    v = cloud_frame(world, null, &time);
    test_int(v->atmos.cloud_count, 0);
    ecs_get_mut(world, view, View)->lighting.atmosphere = true;
    ecs_modified(world, view, View);

    /* Neither has a layer without a texture or without a size */
    ecs_get_mut(world, e, CloudLayer)->texture = 0;
    ecs_modified(world, e, CloudLayer);
    v = cloud_frame(world, null, &time);
    test_int(v->atmos.cloud_count, 0);
    c = ecs_get_mut(world, e, CloudLayer);
    c->texture = tex;
    c->size = 0;
    ecs_modified(world, e, CloudLayer);
    v = cloud_frame(world, null, &time);
    test_int(v->atmos.cloud_count, 0);

    /* Nor a scene without an Atmosphere */
    ecs_get_mut(world, e, CloudLayer)->size = 500;
    ecs_modified(world, e, CloudLayer);
    v = cloud_frame(world, null, &time);
    test_int(v->atmos.cloud_count, 1);
    ecs_remove(world, scene, Atmosphere);
    v = cloud_frame(world, null, &time);
    test_int(v->atmos.cloud_count, 0);

    ecs_fini(world);
}

void CloudLayer_layer_on_atmosphere_entity(void) {
    // atmosphere/clouds
    box_render_null_t *null;
    ecs_entity_t scene, camera;
    double time = 0;
    ecs_world_t *world = cloud_world(&null, &scene, &camera);
    ecs_entity_t tex = cloud_texture(world, null, &time);
    ecs_add(world, scene, CloudLayer);
    ecs_get_mut(world, scene, CloudLayer)->texture = tex;
    ecs_modified(world, scene, CloudLayer);

    const box_render_view_t *v = cloud_frame(world, null, &time);
    test_int(v->atmos.cloud_count, 1);
    test_uint(v->atmos.clouds[0].entity, scene);
    test_flt(v->atmos.clouds[0].altitude, 1500.0f);

    ecs_fini(world);
}

void CloudLayer_offset_wraps_at_large_time(void) {
    // atmosphere/clouds
    box_render_null_t *null;
    ecs_entity_t scene, camera;
    double time = 0;
    ecs_world_t *world = cloud_world(&null, &scene, &camera);
    ecs_entity_t tex = cloud_texture(world, null, &time);
    ecs_entity_t e = cloud_layer(world, scene, tex, 1500);
    CloudLayer *c = ecs_get_mut(world, e, CloudLayer);
    c->offset[0] = 123.5f;
    c->velocity[0] = 13.75f;
    c->velocity[1] = -5.25f;
    ecs_modified(world, e, CloudLayer);
    ecs_set(world, camera, Position, {1000000.0f, 2, -250000.0f});

    /* Ten simulated hours in one frame */
    ecs_progress(world, 36000.0f);
    box_render_sync(world);
    time += (double)36000.0f;
    const box_render_view_t *v = ecs_vec_first(&null->last.views);
    test_int(v->atmos.cloud_count, 1);
    const box_render_cloud_layer_t *l = &v->atmos.clouds[0];
    double x = fmod(123.5 + 13.75 * time, 4000.0);
    double z = fmod(-5.25 * time, 4000.0) + 4000.0;
    test_assert(l->offset[0] >= 0 && l->offset[0] < 4000);
    test_assert(l->offset[1] >= 0 && l->offset[1] < 4000);
    test_assert(fabs((double)l->offset[0] - x) < 1e-2);
    test_assert(fabs((double)l->offset[1] - z) < 1e-2);

    /* The texture coordinate of a far camera stays precise */
    double u = (1000000.0 + (double)l->offset[0]) / 4000.0;
    double w = (-250000.0 + (double)l->offset[1]) / 4000.0;
    u -= floor(u);
    w -= floor(w);
    test_assert(l->origin[0] >= 0 && l->origin[0] < 1);
    test_assert(l->origin[1] >= 0 && l->origin[1] < 1);
    test_assert(fabs((double)l->origin[0] - u) < 1e-6);
    test_assert(fabs((double)l->origin[1] - w) < 1e-6);

    /* As the light cookie computes it */
    LightCookie wind = { .size = 4000, .offset = {123.5f, 0}, .velocity = {13.75f, -5.25f} };
    float out[2];
    box_render_cookie_offset(&wind, time, out);
    test_flt(l->offset[0], out[0]);
    test_flt(l->offset[1], out[1]);

    /* A frame later the pattern moved by velocity times the frame */
    double before = (double)l->offset[0];
    v = cloud_frame(world, null, &time);
    double dx = (double)v->atmos.clouds[0].offset[0] - before;
    test_assert(fabs(dx - 13.75 * (double)DT) < 2e-3);

    ecs_fini(world);
}

void CloudLayer_layer_limit_and_order(void) {
    // atmosphere/clouds
    box_render_null_t *null;
    ecs_entity_t scene, camera;
    double time = 0;
    ecs_world_t *world = cloud_world(&null, &scene, &camera);
    ecs_entity_t tex = cloud_texture(world, null, &time);
    float altitudes[5] = {3000, 500, 2000, 1000, 100};
    ecs_entity_t layers[5];
    int32_t i;
    for (i = 0; i < 5; i ++) {
        layers[i] = cloud_layer(world, scene, tex, altitudes[i]);
    }

    /* The 4 lowest entity ids, by ascending altitude: the last layer, at 100, is ignored with a
     * warning */
    int level = ecs_log_set_level(-4);
    const box_render_view_t *v = cloud_frame(world, null, &time);
    ecs_log_set_level(level);
    test_int(v->atmos.cloud_count, BOX_CLOUD_LAYER_MAX);
    test_uint(v->atmos.clouds[0].entity, layers[1]);
    test_uint(v->atmos.clouds[1].entity, layers[3]);
    test_uint(v->atmos.clouds[2].entity, layers[2]);
    test_uint(v->atmos.clouds[3].entity, layers[0]);
    for (i = 1; i < BOX_CLOUD_LAYER_MAX; i ++) {
        test_assert(v->atmos.clouds[i - 1].altitude < v->atmos.clouds[i].altitude);
    }

    /* Removing a layer lets the ignored one in */
    ecs_delete(world, layers[2]);
    v = cloud_frame(world, null, &time);
    test_int(v->atmos.cloud_count, BOX_CLOUD_LAYER_MAX);
    test_uint(v->atmos.clouds[0].entity, layers[4]);
    test_flt(v->atmos.clouds[0].altitude, 100.0f);
    test_uint(v->atmos.clouds[1].entity, layers[1]);
    test_uint(v->atmos.clouds[2].entity, layers[3]);
    test_uint(v->atmos.clouds[3].entity, layers[0]);

    ecs_fini(world);
}

void CloudLayer_layers_of_other_scene_ignored(void) {
    // atmosphere/clouds
    box_render_null_t *null;
    ecs_entity_t scene, camera;
    double time = 0;
    ecs_world_t *world = cloud_world(&null, &scene, &camera);
    ecs_entity_t tex = cloud_texture(world, null, &time);
    ecs_entity_t other = ecs_new(world);
    ecs_add(world, other, Scene);
    cloud_layer(world, other, tex, 1500);

    const box_render_view_t *v = cloud_frame(world, null, &time);
    test_int(v->atmos.cloud_count, 0);

    ecs_fini(world);
}

void CloudLayer_cookie_casts_layer(void) {
    // atmosphere/clouds
    box_render_null_t *null;
    ecs_entity_t scene, camera;
    double time = 0;
    ecs_world_t *world = cloud_world(&null, &scene, &camera);
    ecs_entity_t tex = cloud_texture(world, null, &time);
    ecs_entity_t e = cloud_layer(world, scene, tex, 1200);
    CloudLayer *c = ecs_get_mut(world, e, CloudLayer);
    c->size = 500;
    c->threshold = 0.4f;
    c->softness = 0.1f;
    c->density = 0.8f;
    c->velocity[0] = 3;
    ecs_modified(world, e, CloudLayer);

    ecs_entity_t sun = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, sun, DirectionalLight, {.intensity = 1});
    ecs_set(world, sun, Rotation, {glm_rad(60), 0, 0});
    ecs_set(world, sun, LightCookie, {.clouds = e, .strength = 0.5f, .size = 9000,
        .height = 100, .threshold = 0.9f, .softness = 0.5f});

    const box_render_view_t *v = cloud_frame(world, null, &time);
    v = cloud_frame(world, null, &time);
    const box_render_view_cookie_t *k = &v->lights.cookie;
    test_uint(k->texture, box_textures_handle(box_textures_get(world), tex));
    test_uint(k->projection, BOX_RENDER_COOKIE_CLOUDS);
    test_flt(k->inv_size, 1.0f / 500.0f);
    test_flt(k->height, 1200.0f);
    test_flt(k->threshold, 0.4f);
    test_flt(k->softness, 0.1f);
    test_flt(k->density, 0.8f);
    test_flt(k->strength, 0.5f);
    test_int(v->atmos.cloud_count, 1);
    test_flt(k->offset[0], v->atmos.clouds[0].offset[0]);
    test_flt(k->offset[1], v->atmos.clouds[0].offset[1]);

    ecs_fini(world);
}

void CloudLayer_cookie_without_layer_casts_none(void) {
    // atmosphere/clouds
    box_render_null_t *null;
    ecs_entity_t scene, camera;
    double time = 0;
    ecs_world_t *world = cloud_world(&null, &scene, &camera);
    ecs_entity_t tex = cloud_texture(world, null, &time);
    ecs_entity_t other = ecs_new_w_pair(world, EcsChildOf, scene);

    ecs_entity_t sun = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, sun, DirectionalLight, {.intensity = 1});
    ecs_set(world, sun, Rotation, {glm_rad(60), 0, 0});
    ecs_set(world, sun, LightCookie, {.clouds = other, .texture = tex, .strength = 1,
        .size = 500, .height = 1500, .threshold = 0.5f, .softness = 0.5f});

    const box_render_view_t *v = cloud_frame(world, null, &time);
    test_uint(v->lights.cookie.texture, 0);

    ecs_fini(world);
}
