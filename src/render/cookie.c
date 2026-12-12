/**
 * @file render/cookie.c
 * @brief Resolves the LightCookie of the first directional light of a view for the backend.
 *
 * The offset the velocity moves the pattern by is computed from the total time in double
 * precision and wrapped to the size, so the uv the shader computes stays precise after hours.
 */

#include "render.h"
#include "shadows.h"
#include "../texture/texture.h"
#include <math.h>

void box_render_cookie_offset(
    const LightCookie *cookie,
    double time,
    float *out)
{
    double size = cookie->size > 0 ? (double)cookie->size : 1.0;
    int32_t i;
    for (i = 0; i < 2; i ++) {
        out[i] = box_wrapf((double)cookie->offset[i] + (double)cookie->velocity[i] * time, size);
    }
}

void box_render_cookie_drift(
    const LightCookie *cookie,
    double time,
    double *out)
{
    double size = (cookie->size > 0 ? (double)cookie->size : 1.0) *
        BOX_RENDER_CLOUD_WEATHER_TILES;
    int32_t i;
    for (i = 0; i < 2; i ++) {
        out[i] = box_wrap((double)cookie->offset[i] + (double)cookie->velocity[i] * time, size);
    }
}

uint32_t box_render_cloud_tile(
    double coord,
    float frac)
{
    double tiles = BOX_RENDER_CLOUD_WEATHER_TILES;
    double tile = floor(box_wrap(coord, tiles) - (double)frac + 0.5);

    return (uint32_t)box_wrap(tile, tiles);
}

/** Get the cookie that casts the shadows of the CloudLayer of the clouds of a cookie: the
 * values of the layer in a copy of the cookie.
 *
 * @param world The world
 * @param cookie The cookie, with clouds
 * @param out Receives the copy
 * @return The layer, NULL when the entity has none
 */
static const CloudLayer* box_render_cookie_clouds(
    const ecs_world_t *world,
    const LightCookie *cookie,
    LightCookie *out)
{
    const CloudLayer *result = ecs_is_alive(world, cookie->clouds)
        ? ecs_get(world, cookie->clouds, CloudLayer)
        : NULL;
    *out = *cookie;
    if (result) {
        out->texture = result->texture;
        out->projection = LightCookieProjectionPlane;
        out->size = result->size;
        out->height = result->altitude;
        glm_vec2_copy(ECS_CONST_CAST(float*, result->offset), out->offset);
        glm_vec2_copy(ECS_CONST_CAST(float*, result->velocity), out->velocity);
        out->threshold = result->threshold;
        out->softness = result->softness;
    } else {
        out->texture = 0;
    }

    return result;
}

void box_render_cookie_resolve(
    const ecs_world_t *world,
    ecs_entity_t light,
    double time,
    double cloud_time,
    box_render_view_cookie_t *out)
{
    const LightCookie *c = light && ecs_is_alive(world, light)
        ? ecs_get(world, light, LightCookie)
        : NULL;
    LightCookie from_clouds;
    const CloudLayer *layer = c && c->clouds
        ? box_render_cookie_clouds(world, c, &from_clouds)
        : NULL;
    if (c && c->clouds) {
        c = &from_clouds;
        time = cloud_time;
    }

    WorldTransform transform_buf;
    const WorldTransform *transform = c ? box_transform_world(world, light, &transform_buf) : NULL;
    uint32_t handle = c && c->texture && c->size > 0 && c->strength != 0
        ? box_textures_handle(box_textures_get(world), c->texture)
        : 0;
    ecs_os_memset_t(out, 0, box_render_view_cookie_t);
    if (!handle) {
        goto done;
    }

    out->texture = handle;
    out->projection = layer ? BOX_RENDER_COOKIE_CLOUDS : (uint32_t)c->projection;
    out->density = layer ? glm_max(layer->density, 0.0f) : 0.0f;
    out->inv_size = 1.0f / c->size;
    out->height = c->height;
    out->threshold = c->threshold;
    out->softness = c->softness;
    out->strength = c->strength;
    box_render_cookie_offset(c, time, out->offset);
    glm_vec3_copy((vec3){1, 0, 0}, out->axis_x);
    glm_vec3_copy((vec3){0, 1, 0}, out->axis_y);
    if (transform) {
        glm_vec3_copy(ECS_CONST_CAST(float*, transform->basis[0]), out->axis_x);
        glm_vec3_copy(ECS_CONST_CAST(float*, transform->basis[1]), out->axis_y);
        glm_vec3_normalize(out->axis_x);
        glm_vec3_normalize(out->axis_y);
    }

    double origin[3], size = (double)c->size, along[2], drift[2];
    int32_t i;
    box_render_origin(world, origin);
    if (c->projection == LightCookieProjectionPlane) {
        along[0] = origin[0];
        along[1] = origin[2];
        out->height = (float)((double)c->height - origin[1]);
    } else {
        along[0] = (double)out->axis_x[0] * origin[0] +
            (double)out->axis_x[1] * origin[1] + (double)out->axis_x[2] * origin[2];
        along[1] = (double)out->axis_y[0] * origin[0] + (double)out->axis_y[1] * origin[1] +
            (double)out->axis_y[2] * origin[2];
    }

    box_render_cookie_drift(c, time, drift);
    for (i = 0; i < 2; i ++) {
        if (along[i] != 0.0) {
            out->offset[i] = box_wrapf(
                (double)out->offset[i] + along[i], size);
        }

        out->tile[i] = box_render_cloud_tile((drift[i] + along[i]) / size,
            (float)((double)out->offset[i] / size));
    }

done:
    return;
}
