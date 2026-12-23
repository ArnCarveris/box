/**
 * @file render/lights_cull.c
 * @brief Culls the point and spot lights that no view of their scene can see before they are
 * collected: a light lights nothing past its range, so its range sphere outside the frustum of
 * every view, or smaller than BOX_LIGHTS_CULL_PIXELS on all of them, changes no pixel. In a
 * portal-room scene neither does a light no view sees through portals (portal_lights.h).
 *
 * Reflection probes, planar reflections and bakes render the lights of a scene from elsewhere,
 * so a world with probes or planar reflections and a scene that bakes keep every light.
 */

#include "lights.h"
#include "view_sight.h"
#include <math.h>

/** Projected diameter in pixels below which the range sphere of a light is culled */
#define BOX_LIGHTS_CULL_PIXELS (2.0f)

/** Get the largest height in pixels a view renders at, of every surface.
 *
 * @param world The world
 * @return The height, 0 when no surface knows its size
 */
static int32_t box_lights_cull_height(
    const ecs_world_t *world)
{
    int32_t result = 0, i;
    if (!ecs_id(SurfaceStatus)) {
        goto done;
    }

    ecs_iter_t it = ecs_each_id(world, ecs_id(SurfaceStatus));
    while (ecs_each_next(&it)) {
        const SurfaceStatus *status = ecs_field(&it, SurfaceStatus, 0);
        for (i = 0; i < it.count; i ++) {
            result = glm_max(result, status[i].render_height);
        }
    }
done:
    return result;
}

/** Write the cull view of a view: the frustum of the view, the position of its camera and its
 * pixels per unit.
 *
 * @param v The view
 * @param height Largest height in pixels a view renders at, 0 for unknown
 * @param out Receives the cull view, its scene set by the caller
 */
static void box_lights_cull_view(
    const box_render_view_t *v,
    int32_t height,
    box_light_cull_view_t *out)
{
    const Camera *c = box_render_view_cull_camera(v);
    out->frustum = v->frustum;
    glm_vec3_copy(box_render_view_cull_transform(v)[3], out->eye);
    out->pixels = 0.0f;
    if (!c->ortho && height > 0 && c->fov > 0) {
        out->pixels = (float)height / (2.0f * tanf(glm_rad(c->fov) * 0.5f));
    }
}

/** Check whether a view renders this frame.
 *
 * The view of a texture surface with a SurfaceSchedule renders only while the schedule does:
 * not paused and what it names seen by a window view, as box_surface_schedule_due decides later
 * in the frame. A view waiting for the interval still renders, its lights stay on between.
 *
 * A queued frame capture renders the surface whatever the schedule.
 *
 * @param world The world
 * @param p The packet of the frame
 * @param v The view
 * @return Whether the view renders
 */
static bool box_lights_cull_view_renders(
    const ecs_world_t *world,
    const box_render_packet_t *p,
    const box_render_view_t *v)
{
    const SurfaceSchedule *schedule = NULL;
    const SurfaceScheduleStatus *status = NULL;
    ecs_entity_t surface = 0;
    bool result = true;

    if (!ecs_id(SurfaceSchedule) || !ecs_id(SurfaceScheduleStatus)) {
        goto done;
    }

    surface = box_render_view_texture_surface(world, v);
    if (surface) {
        schedule = ecs_get(world, surface, SurfaceSchedule);
        status = ecs_get(world, surface, SurfaceScheduleStatus);
    }

    if (!schedule || !status || !status->renders || status->captures) {
        goto done;
    }

    result = !schedule->paused && (!schedule->seen ||
        box_render_window_views_see(world, p, schedule->seen, schedule->radius, schedule->range));

done:
    return result;
}

void box_lights_cull_views(
    ecs_world_t *world,
    box_render_lights_t *l,
    const box_render_packet_t *p)
{
    int32_t i, count = ecs_vec_count(&p->views), height = 0;
    ecs_vec_clear(&l->cull_views);
    l->cull = !(ecs_id(ReflectionProbe) && ecs_count_id(world, ecs_id(ReflectionProbe))) &&
        !(ecs_id(PlanarReflection) && ecs_count_id(world, ecs_id(PlanarReflection)));
    if (l->cull && count) {
        height = box_lights_cull_height(world);
    }

    for (i = 0; l->cull && i < count; i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
        box_light_cull_view_t *out = ecs_vec_append_t(NULL, &l->cull_views,
            box_light_cull_view_t);
        out->scene = v->light_settings.scene;
        box_lights_cull_view(v, height, out);
        out->rendered = box_lights_cull_view_renders(world, p, v);
    }
}

/** Check whether a cull view can see a sphere.
 *
 * @param cv The cull view
 * @param center Center of the sphere
 * @param radius Radius of the sphere
 * @return Whether the sphere may be in its frustum and is not too small
 */
static bool box_lights_cull_sees(
    const box_light_cull_view_t *cv,
    const float *center,
    float radius)
{
    bool result = box_render_frustum_sees(&cv->frustum, center, radius, NULL, NULL);
    if (result && cv->pixels > 0) {
        float dist = glm_vec3_distance(ECS_CONST_CAST(float*, cv->eye),
            ECS_CONST_CAST(float*, center));
        result = dist <= radius ||
            2.0f * radius * cv->pixels >= BOX_LIGHTS_CULL_PIXELS * (dist - radius);
    }

    return result;
}

bool box_lights_culled(
    box_render_lights_t *l,
    const box_light_scene_t *s,
    const WorldTransform *transform,
    float range,
    ecs_entity_t owner)
{
    bool viewed = false, seen = false;
    int32_t i, count = ecs_vec_count(&l->cull_views);
    if (!l->cull || s->baking || !transform) {
        goto done;
    }

    vec3 center;
    box_dvec3_rel(transform->position, s->origin, center);
    float radius = range * box_transform_world_scale(transform);
    for (i = 0; i < count && !seen; i ++) {
        const box_light_cull_view_t *cv = ecs_vec_get_t(
            &l->cull_views, box_light_cull_view_t, i);
        if (cv->scene == s->scene) {
            viewed = true;
            seen = cv->rendered && box_lights_cull_sees(cv, center, radius) &&
                box_render_portal_lights_seen(l->portals, i, s->scene, center, radius, owner);
        }
    }

    if (viewed && !seen) {
        box_portal_light_t warped[BOX_PORTAL_LIGHT_WARPS];
        int32_t k, warps = box_render_portal_lights_warped(l->portals, s->scene, center, radius,
            owner, warped);
        for (i = 0; i < count * warps && !seen; i ++) {
            const box_light_cull_view_t *cv = ecs_vec_get_t(
                &l->cull_views, box_light_cull_view_t, i / warps);
            k = i % warps;
            seen = cv->scene == s->scene && cv->rendered && box_render_portal_lights_warped_seen(
                l->portals, i / warps, s->scene, &warped[k], center) &&
                box_lights_cull_sees(cv, center, radius);
        }
    }
done:
    return viewed && !seen;
}
