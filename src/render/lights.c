/**
 * @file render/lights.c
 * @brief Collects the lights of every scene into light buffers and gives every view its lights.
 *
 * Lights are gathered per scene each frame, directional first, a buffer uploaded on change. A
 * scene without lights gets the default sun, without AmbientLight the default ambient; an
 * Atmosphere attenuates its sun and moon, else a TimeOfDay its own by the fallback.
 *
 * With LightBake views get the Mixed and Realtime lights, captures the Mixed and Baked ones over
 * a black ambient and the Mixed ones over a pass, while every light is Mixed all share the view
 * list (see box_lights_push); shadowed spot and point lights of the view list get atlas tiles.
 */

#include "lights.h"
#include "atmosphere.h"
#include "shadows.h"
#include "transitions.h"
#include "packet_light.h"
#include <float.h>
#include <math.h>

/** Singleton that owns the state of the light extract */
typedef struct RenderLights {
    box_render_lights_t *state; /**< The state */
} RenderLights;

static ECS_COMPONENT_DECLARE(RenderLights);

/** Lights the light buffer of a scene holds at least */
#define BOX_LIGHTS_MIN_CAPACITY (16)

/** Edge in texels of the shadow tile of the sun through a warp */
#define BOX_LIGHTS_SUN_TILE (512)

/** Buffer handle of the shared buffer that holds the default sun */
#define BOX_LIGHTS_DEFAULT_BUFFER (BOX_RENDER_BUFFER_LIGHT_FIRST)

/** Direction toward the default sun, in world space */
static const float box_lights_sun[3] = { 0.35f, 0.8f, 0.5f };

/** Linear color of the default sun, which has intensity pi so it lights a facing white surface
 * at about its base color */
static const float box_lights_sun_color[3] = { 1.0f, 0.96f, 0.9f };

/** Linear default ambient light from above */
static const float box_lights_sky[3] = { 0.18f, 0.22f, 0.3f };

/** Linear default ambient light from below */
static const float box_lights_ground[3] = { 0.08f, 0.07f, 0.06f };

/** Linear value of every display encoded channel value */
float box_lights_srgb[256];

/** Fill the conversion table of display encoded channels, once per process.
 */
static void box_lights_table_init(void)
{
    int32_t i;
    for (i = 0; i < 256; i ++) {
        box_lights_srgb[i] = box_srgb8_to_linear((uint8_t)i);
    }
}

/** Prepare an empty list of lights.
 *
 * @param list The list
 */
void box_lights_list_init(
    box_light_list_t *list)
{
    ecs_os_memset_t(list, 0, box_light_list_t);
    ecs_vec_init_t(NULL, &list->lights, box_render_light_t, 0);
    ecs_vec_init_t(NULL, &list->entities, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &list->modes, uint8_t, 0);
    ecs_vec_init_t(NULL, &list->sent, box_render_light_t, 0);
}

/** Free a list of lights; its light buffer is released by the caller.
 *
 * @param list The list
 */
void box_lights_list_fini(
    box_light_list_t *list)
{
    ecs_vec_fini_t(NULL, &list->lights, box_render_light_t);
    ecs_vec_fini_t(NULL, &list->entities, ecs_entity_t);
    ecs_vec_fini_t(NULL, &list->modes, uint8_t);
    ecs_vec_fini_t(NULL, &list->sent, box_render_light_t);
}

/** Empty a list of lights for a new frame, keeping its light buffer.
 *
 * @param list The list
 */
void box_lights_list_clear(
    box_light_list_t *list)
{
    ecs_vec_clear(&list->lights);
    ecs_vec_clear(&list->entities);
    ecs_vec_clear(&list->modes);
    list->directional = 0;
    list->warped = 0;
}

/** Copy the lights of a list into an empty one.
 *
 * @param dst The empty list
 * @param src The list copied
 */
static void box_lights_list_copy(
    box_light_list_t *dst,
    const box_light_list_t *src)
{
    int32_t count = ecs_vec_count(&src->lights);
    ecs_vec_set_count_t(NULL, &dst->lights, box_render_light_t, count);
    ecs_vec_set_count_t(NULL, &dst->entities, ecs_entity_t, count);
    ecs_vec_set_count_t(NULL, &dst->modes, uint8_t, count);
    if (count) {
        ecs_os_memcpy_n(ecs_vec_first(&dst->lights), ecs_vec_first(&src->lights),
            box_render_light_t, count);
        ecs_os_memcpy_n(ecs_vec_first(&dst->entities), ecs_vec_first(&src->entities),
            ecs_entity_t, count);
        ecs_os_memcpy_n(ecs_vec_first(&dst->modes), ecs_vec_first(&src->modes), uint8_t, count);
    }

    dst->directional = src->directional;
}

/** Find the lights of a scene.
 *
 * @param l The state
 * @param scene The scene root
 * @return Index of the scene, -1 when it has no entry
 */
int32_t box_lights_find(
    box_render_lights_t *l,
    ecs_entity_t scene)
{
    ecs_map_val_t *index = ecs_map_get(&l->lookup, scene + 1);

    return index ? (int32_t)*index - 1 : -1;
}

box_light_scene_t* box_lights_ensure(
    box_render_lights_t *l,
    ecs_entity_t scene)
{
    int32_t k, index = box_lights_find(l, scene);
    if (index == -1) {
        index = ecs_vec_count(&l->scenes);
        box_light_scene_t *s = ecs_vec_append_t(NULL, &l->scenes, box_light_scene_t);
        ecs_os_memset_t(s, 0, box_light_scene_t);
        s->scene = scene;
        s->root = scene;
        for (k = 0; k < BOX_LIGHTS_LISTS; k ++) {
            box_lights_list_init(&s->lists[k]);
        }

        box_lights_atlas_init(s);

        ecs_map_insert(&l->lookup, scene + 1, (ecs_map_val_t)index + 1);
    }

    box_light_scene_t *result = ecs_vec_get_t(&l->scenes, box_light_scene_t, index);
    box_dvec3_copy(l->origin, result->origin);

    return result;
}

/** Find the lights of the place an entity is part of the sun and sky of (box_sector_place),
 * adding an entry when it has none.
 *
 * @param world The world
 * @param l The state
 * @param e The entity
 * @param scene The scene of the entity
 * @return The place, valid until the next entry is added
 */
static box_light_scene_t* box_lights_ensure_place(
    const ecs_world_t *world,
    box_render_lights_t *l,
    ecs_entity_t e,
    ecs_entity_t scene)
{
    box_light_scene_t *result = box_lights_ensure(l, box_sector_place(world, e, scene));
    result->root = scene;

    return result;
}

/** Forget the lights of the previous frame of every scene.
 *
 * @param l The state
 */
static void box_lights_reset(
    box_render_lights_t *l)
{
    int32_t i, k;
    for (i = 0; i < ecs_vec_count(&l->scenes); i ++) {
        box_light_scene_t *s = ecs_vec_get_t(&l->scenes, box_light_scene_t, i);
        for (k = 0; k < BOX_LIGHTS_LISTS; k ++) {
            box_lights_list_clear(&s->lists[k]);
        }

        s->has_lights = false;
        s->baking = false;
        s->split = false;
        s->atmos_unlit = false;
        ecs_os_memset_t(&s->atmos, 0, box_light_atmos_t);
        ecs_os_memset_t(&s->tod, 0, box_light_tod_t);
        s->has_ambient = false;
        glm_vec3_zero(s->sky);
        glm_vec3_zero(s->ground);
        ecs_vec_clear(&s->casters);
        ecs_vec_clear(&s->suns);
        ecs_vec_clear(&s->atlas.records);
        ecs_vec_clear(&s->atlas.tiles);
        s->atlas.found = false;
    }
}

void box_lights_color(
    const Rgb *rgb,
    float intensity,
    float *out)
{
    out[0] = (rgb ? box_lights_srgb[rgb->r] : 1.0f) * intensity;
    out[1] = (rgb ? box_lights_srgb[rgb->g] : 1.0f) * intensity;
    out[2] = (rgb ? box_lights_srgb[rgb->b] : 1.0f) * intensity;
}

/** Write the normalized local +Z axis of a transform.
 *
 * @param transform The world transform, NULL for the identity
 * @param out Receives the axis
 */
static void box_lights_axis(
    const WorldTransform *transform,
    float *out)
{
    if (transform) {
        glm_vec3_copy(ECS_CONST_CAST(float*, transform->basis[2]), out);
    } else {
        glm_vec3_copy((vec3){0, 0, 1}, out);
    }

    if (glm_vec3_norm(out) > 0) {
        glm_vec3_normalize(out);
    } else {
        glm_vec3_copy((vec3){0, 0, 1}, out);
    }
}

/** Write a light with a position, a range and no cone.
 *
 * @param transform World transform of the light, NULL for a directional light (no position)
 * @param origin Render origin the position is relative to
 * @param rgb Color of the light, NULL for white
 * @param intensity Irradiance scale in local units, times the square of the scale
 * @param range Local distance at which the light reaches zero, times the scale
 * @param scale Uniform world scale of the light (box_transform_world_scale), 1 for none
 * @param out Receives the light
 */
static void box_lights_point(
    const WorldTransform *transform,
    const double *origin,
    const Rgb *rgb,
    float intensity,
    float range,
    float scale,
    box_render_light_t *out)
{
    ecs_os_memset_t(out, 0, box_render_light_t);
    if (transform) {
        box_dvec3_rel(transform->position, origin, out->position);
    }

    out->shadow = BOX_RENDER_SHADOW_NONE;
    out->range = range * scale;
    box_lights_color(rgb, intensity * scale * scale, out->color);
    glm_vec3_copy((vec3){0, 0, 1}, out->direction);
    out->spot_scale = 0.0f;
    out->spot_offset = 1.0f;
}

void box_lights_cone(
    float inner,
    float outer,
    box_render_light_t *out)
{
    float o = glm_clamp(outer, 0.01f, 89.9f);
    float i = glm_clamp(inner, 0.0f, o);
    float cos_outer = cosf(glm_rad(o));
    float cos_inner = cosf(glm_rad(i));
    out->spot_scale = 1.0f / glm_max(cos_inner - cos_outer, 1e-4f);
    out->spot_offset = -cos_outer * out->spot_scale;
}

/** Append a light to a list.
 *
 * @param list The list
 * @param e The light entity
 * @param mode The bake mode of the light
 * @param light The light, directional when its range is 0
 */
void box_lights_append(
    box_light_list_t *list,
    ecs_entity_t e,
    LightBakeMode mode,
    const box_render_light_t *light)
{
    *ecs_vec_append_t(NULL, &list->lights, box_render_light_t) = *light;
    *ecs_vec_append_t(NULL, &list->entities, ecs_entity_t) = e;
    *ecs_vec_append_t(NULL, &list->modes, uint8_t) = (uint8_t)mode;
    list->directional += light->range > 0 ? 0u : 1u;
}

/** Append a light to the lists of its scene that its bake mode puts it in. Without LightBake
 * that is the view list. With it the view list takes every light but the Baked ones.
 *
 * The first light that is not Mixed splits the capture lists off the view list, which until
 * then held Mixed lights only. The capture list takes every light but the Realtime ones, the
 * mixed list the Mixed ones and the baked list the Baked ones.
 *
 * @param s The scene
 * @param e The light entity
 * @param mode The bake mode of the light
 * @param light The light, directional when its range is 0
 */
static void box_lights_push(
    box_light_scene_t *s,
    ecs_entity_t e,
    LightBakeMode mode,
    const box_render_light_t *light)
{
    box_light_list_t *lists = s->lists;
    if (s->baking && mode != LightBakeModeMixed && !s->split) {
        box_lights_list_copy(&lists[BOX_LIGHTS_CAPTURE], &lists[BOX_LIGHTS_VIEW]);
        box_lights_list_copy(&lists[BOX_LIGHTS_MIXED], &lists[BOX_LIGHTS_VIEW]);
        s->split = true;
    }

    if (!s->baking || mode != LightBakeModeBaked) {
        box_lights_append(&lists[BOX_LIGHTS_VIEW], e, mode, light);
    }

    if (s->split && mode != LightBakeModeRealtime) {
        box_lights_append(&lists[BOX_LIGHTS_CAPTURE], e, mode, light);
        box_lights_append(&lists[mode == LightBakeModeMixed ? BOX_LIGHTS_MIXED : BOX_LIGHTS_BAKED],
            e, mode, light);
    }
}

/** Write the default sun, of intensity pi.
 *
 * @param out Receives the light
 */
static void box_lights_default_sun(
    box_render_light_t *out)
{
    ecs_os_memset_t(out, 0, box_render_light_t);
    glm_vec3_normalize_to(ECS_CONST_CAST(float*, box_lights_sun), out->position);
    glm_vec3_scale(ECS_CONST_CAST(float*, box_lights_sun_color), GLM_PIf, out->color);
    glm_vec3_copy((vec3){0, 0, 1}, out->direction);
    out->spot_offset = 1.0f;
    out->shadow = BOX_RENDER_SHADOW_NONE;
}

/** Attenuate the sun or moon of an atmosphere by the transmittance toward it and its fade at
 * the horizon, and remember its direction and transmittance for the AtmosphereStatus.
 *
 * @param a The atmosphere, valid
 * @param target The sun or moon of the atmosphere
 * @param radius Angular radius of the disk of the light in degrees
 * @param light The directional light, its color is attenuated
 */
static void box_lights_atmos_light(
    box_light_atmos_t *a,
    box_light_atmos_light_t *target,
    float radius,
    box_render_light_t *light)
{
    float fade;
    int32_t c;
    target->found = true;
    glm_vec3_copy(light->position, target->direction);
    glm_vec3_copy(light->color, target->color);
    box_atmos_transmittance(&a->medium, a->value.ground_altitude, target->direction[1],
        target->transmittance);
    fade = box_atmos_horizon_fade(target->direction[1], radius);
    target->fade = fade;
    for (c = 0; c < 3; c ++) {
        light->color[c] *= target->transmittance[c] * fade;
        target->attenuated[c] = light->color[c];
    }
}

/** Attenuate a directional light that is the sun or the moon of the atmosphere of its scene.
 *
 * @param s The scene of the light
 * @param e The light entity
 * @param light The light, its color is attenuated
 */
static void box_lights_atmos_directional(
    box_light_scene_t *s,
    ecs_entity_t e,
    box_render_light_t *light)
{
    box_light_atmos_t *a = &s->atmos;
    const Atmosphere *v = &a->value;
    if (!a->entity || a->error) {
        goto done;
    }

    if (!a->sun.found && v->sun && e == v->sun) {
        box_lights_atmos_light(a, &a->sun, v->sun_radius, light);
    } else if (!a->moon.found && v->moon && e == v->moon) {
        box_lights_atmos_light(a, &a->moon, v->moon_radius, light);
    }

done:
    return;
}

/** Attenuate a directional light that is the sun or the moon of the TimeOfDay of a scene
 * without an Atmosphere by the fallback of the time of day.
 *
 * Without TimeOfDay.sun the sun is the first directional light of the scene that is not the
 * moon.
 *
 * @param s The scene of the light
 * @param e The light entity
 * @param light The light, its color is attenuated
 */
static void box_lights_tod_directional(
    box_light_scene_t *s,
    ecs_entity_t e,
    box_render_light_t *light)
{
    box_light_tod_t *t = &s->tod;
    if (!t->entity || s->atmos.entity) {
        goto done;
    }

    if (!t->sun_found && (t->sun ? e == t->sun : e != t->moon)) {
        t->sun_found = true;
        box_tod_fallback(light->position[1], light->color);
    } else if (!t->moon_found && t->moon && e == t->moon) {
        t->moon_found = true;
        box_tod_fallback(light->position[1], light->color);
    }

done:
    return;
}

void box_lights_punctual(
    box_light_scene_t *s,
    ecs_entity_t e,
    const WorldTransform *transform,
    const Rgb *rgb,
    const PointLight *point,
    const SpotLight *spot,
    const box_render_light_transition_t *lt)
{
    box_render_light_t out;
    int32_t index = ecs_vec_count(&s->lists[BOX_LIGHTS_VIEW].lights);
    float intensity = point ? point->intensity : spot->intensity;
    float range = point ? point->range : spot->range;
    LightBakeMode bake = point ? point->bake : spot->bake;
    bool shadows = point ? point->shadows : spot->shadows;
    float scale = transform ? box_transform_world_scale(transform) : 1.0f;
    if (!(intensity > 0 && range * scale > 0) && !lt) {
        goto done;
    }

    box_lights_point(transform, s->origin, rgb, intensity,
        lt ? glm_max(range, BOX_LIGHTS_MIN_RANGE) : range, scale, &out);
    if (spot) {
        box_lights_axis(transform, out.direction);
        box_lights_cone(spot->inner_angle, spot->outer_angle, &out);
    }

    box_lights_push(s, e, bake, &out);
    if (shadows && bake != LightBakeModeBaked &&
        ecs_vec_count(&s->lists[BOX_LIGHTS_VIEW].lights) > index)
    {
        float outer = spot ? glm_clamp(spot->outer_angle, 0.01f, 89.9f) : 0;
        *ecs_vec_append_t(NULL, &s->casters, box_light_caster_t) = (box_light_caster_t){
            .entity = e,
            .index = index,
            .resolution = point ? point->shadow_resolution : spot->shadow_resolution,
            .range = (lt ? glm_max(lt->range, range) : range) * scale,
            .outer = spot && lt ? glm_clamp(glm_max(lt->outer, outer), 0.01f, 89.9f) : outer,
            .point = point != NULL
        };
    }
done:
    return;
}

/** Collect the lights one query matches into the scenes they belong to.
 *
 * The scene of a light comes from the Scene(self|up) field of the query. A directional light goes
 * to its place (box_sector_place), a point or spot light always to its scene. Its Rgb may be
 * inherited from a prefab, which the field then holds once for every row.
 *
 * @param world The world
 * @param l The state
 * @param q The query, with the light component, WorldTransform, Rgb and Scene
 * @param kind 0 for directional, 1 for point and 2 for spot lights
 */
static void box_lights_collect(
    ecs_world_t *world,
    box_render_lights_t *l,
    ecs_query_t *q,
    int32_t kind)
{
    const box_render_light_transition_t *lights = NULL;
    bool lit = box_render_transitions_lights(l->transitions, &lights) > 0;
    ecs_iter_t it = ecs_query_iter(world, q);
    while (ecs_query_next(&it)) {
        const WorldTransform *transforms = ecs_field(&it, WorldTransform, 1);
        bool spread = box_transform_spread(world, it.table);
        const Rgb *colors = ecs_field(&it, Rgb, 2);
        int32_t color_step = colors && ecs_field_is_self(&it, 2) ? 1 : 0;
        box_light_scene_t *s = NULL;
        ecs_entity_t scene = 0;
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            WorldTransform buf;
            const WorldTransform *transform = spread
                ? box_transform_spread_world(world, it.entities[i], &buf)
                : transforms ? &transforms[i] : NULL;
            const Rgb *rgb = colors ? &colors[i * color_step] : NULL;
            ecs_entity_t member = box_view_scene_field(&it, 3, i);
            if (kind == 0) {
                s = box_lights_ensure_place(world, l, it.entities[i], member);
            } else if (!s || member != scene) {
                scene = member;
                s = box_lights_ensure(l, scene);
            }

            s->has_lights = true;
            if (kind == 0) {
                const DirectionalLight *d = &ecs_field(&it, DirectionalLight, 0)[i];
                box_render_light_t out;
                box_lights_point(NULL, s->origin, rgb, d->intensity, 0, 1.0f, &out);
                box_lights_axis(transform, out.position);
                glm_vec3_negate(out.position);
                *ecs_vec_append_t(NULL, &s->suns, box_light_sun_t) =
                    (box_light_sun_t){ it.entities[i], out };
                box_lights_atmos_directional(s, it.entities[i], &out);
                box_lights_tod_directional(s, it.entities[i], &out);
                if (d->intensity > 0) {
                    box_lights_push(s, it.entities[i], d->bake, &out);
                }
            } else {
                const PointLight *point = kind == 1 ? &ecs_field(&it, PointLight, 0)[i] : NULL;
                const SpotLight *spot = kind == 2 ? &ecs_field(&it, SpotLight, 0)[i] : NULL;
                const box_render_light_transition_t *lt = lit ?
                    box_render_transitions_light(l->transitions, it.entities[i]) : NULL;
                float range = point ? point->range : spot->range;
                ecs_entity_t owner = box_sector_owner(world, it.entities[i]);
                if (box_lights_culled(l, s, transform, lt ? glm_max(lt->range, range) : range,
                    owner))
                {
                    l->stats.culled ++;
                } else {
                    box_lights_punctual(s, it.entities[i], transform, rgb, point, spot, lt);
                }
            }
        }
    }
}

/** Give the atmosphere of every scene and place in this frame to its scene or place, the first
 * one of a scene that has several.
 *
 * @param world The world
 * @param l The state
 */
static void box_lights_collect_atmospheres(
    ecs_world_t *world,
    box_render_lights_t *l)
{
    if (l->atmospheres) {
        ecs_iter_t it = ecs_query_iter(world, l->atmospheres);
        while (ecs_query_next(&it)) {
            const Atmosphere *values = ecs_field(&it, Atmosphere, 0);
            int32_t i;
            for (i = 0; i < it.count; i ++) {
                box_light_scene_t *s = box_lights_ensure_place(world, l, it.entities[i],
                    box_view_scene_field(&it, 1, i));
                box_light_atmos_t *a = &s->atmos;
                if (!a->entity) {
                    a->entity = it.entities[i];
                    a->value = values[i];
                    a->error = box_atmos_error(&values[i]);
                    if (!a->error) {
                        box_atmos_medium(&values[i].medium, &a->medium);
                    }
                }
            }
        }
    }
}

/** Give the time of day of every scene and place in this frame to its scene or place, the first
 * one of a scene that has several.
 *
 * @param world The world
 * @param l The state
 */
static void box_lights_collect_times(
    ecs_world_t *world,
    box_render_lights_t *l)
{
    if (l->times) {
        ecs_iter_t it = ecs_query_iter(world, l->times);
        while (ecs_query_next(&it)) {
            const TimeOfDay *values = ecs_field(&it, TimeOfDay, 0);
            int32_t i;
            for (i = 0; i < it.count; i ++) {
                box_light_scene_t *s = box_lights_ensure_place(world, l, it.entities[i],
                    box_view_scene_field(&it, 1, i));
                if (!s->tod.entity) {
                    s->tod.entity = it.entities[i];
                    s->tod.sun = values[i].sun;
                    s->tod.moon = values[i].moon;
                }
            }
        }
    }
}

/** Keep the scenes with a valid atmosphere and no light entities from the default sun.
 *
 * @param l The state
 */
static void box_lights_atmos_unlit(
    box_render_lights_t *l)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&l->scenes); i ++) {
        box_light_scene_t *s = ecs_vec_get_t(&l->scenes, box_light_scene_t, i);
        const box_light_atmos_t *a = &s->atmos;
        s->atmos_unlit = a->entity && !a->error && !s->has_lights;
    }
}

/** Scale the moon light of a list by its illumination.
 *
 * @param list The list
 * @param moon The moon entity
 * @param illumination The lit fraction of the moon
 */
static void box_lights_list_moon(
    box_light_list_t *list,
    ecs_entity_t moon,
    float illumination)
{
    const ecs_entity_t *entities = ecs_vec_first_t(&list->entities, ecs_entity_t);
    int32_t i;
    for (i = 0; i < (int32_t)list->directional; i ++) {
        if (entities[i] == moon) {
            box_render_light_t *light = ecs_vec_get_t(&list->lights, box_render_light_t, i);
            glm_vec3_scale(light->color, illumination, light->color);
        }
    }
}

/** Move the brightest directional light of a list to its start, keeping the order of the
 * others. Of lights equally bright the first stays first.
 *
 * @param list The list
 */
static void box_lights_list_brightest(
    box_light_list_t *list)
{
    box_render_light_t *lights = ecs_vec_first_t(&list->lights, box_render_light_t);
    ecs_entity_t *entities = ecs_vec_first_t(&list->entities, ecs_entity_t);
    uint8_t *modes = ecs_vec_first_t(&list->modes, uint8_t);
    int32_t i, brightest = 0;
    for (i = 1; i < (int32_t)list->directional; i ++) {
        if (glm_luminance(lights[i].color) > glm_luminance(lights[brightest].color)) {
            brightest = i;
        }
    }

    if (brightest > 0) {
        box_render_light_t light = lights[brightest];
        ecs_entity_t e = entities[brightest];
        uint8_t mode = modes[brightest];
        ecs_os_memmove_n(&lights[1], &lights[0], box_render_light_t, brightest);
        ecs_os_memmove_n(&entities[1], &entities[0], ecs_entity_t, brightest);
        ecs_os_memmove_n(&modes[1], &modes[0], uint8_t, brightest);
        lights[0] = light;
        entities[0] = e;
        modes[0] = mode;
    }
}

/** Scale the moon of every scene with a valid atmosphere by its illumination, which needs the
 * sun, and put the brightest directional light of the scene first in its lists so that it
 * casts the shadows: the sun by day, the moon after sunset.
 *
 * @param l The state
 */
static void box_lights_atmos_moonlight(
    box_render_lights_t *l)
{
    int32_t i, k;
    for (i = 0; i < ecs_vec_count(&l->scenes); i ++) {
        box_light_scene_t *s = ecs_vec_get_t(&l->scenes, box_light_scene_t, i);
        box_light_atmos_t *a = &s->atmos;
        if (!a->entity || a->error) {
            continue;
        }

        if (a->moon.found) {
            a->moon_illumination = a->sun.found
                ? box_atmos_moon_illumination(a->sun.direction, a->moon.direction)
                : 0.0f;
            glm_vec3_scale(a->moon.attenuated, a->moon_illumination, a->moon.attenuated);
        }

        for (k = 0; k < BOX_LIGHTS_LISTS; k ++) {
            if (a->moon.found) {
                box_lights_list_moon(&s->lists[k], a->value.moon, a->moon_illumination);
            }

            box_lights_list_brightest(&s->lists[k]);
        }
    }
}

/** Write the transmittances, the error and the lut_version of the atmosphere of every scene
 * into its AtmosphereStatus when they changed.
 *
 * @param it The iterator of the system
 * @param l The state
 */
static void box_lights_atmos_status(
    ecs_iter_t *it,
    box_render_lights_t *l)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&l->scenes); i ++) {
        const box_light_scene_t *s = ecs_vec_get_t(&l->scenes, box_light_scene_t, i);
        const box_light_atmos_t *a = &s->atmos;
        const AtmosphereStatus *status = a->entity
            ? ecs_get(it->world, a->entity, AtmosphereStatus)
            : NULL;
        if (!status) {
            continue;
        }

        AtmosphereStatus value = *status;
        value.lut_version = box_render_atmosphere_version(it->world, s->scene, a->entity,
            status->lut_version);
        glm_vec3_zero(value.sun_transmittance);
        glm_vec3_zero(value.moon_transmittance);
        value.moon_illumination = 0.0f;
        if (!a->error && a->sun.found) {
            glm_vec3_copy(ECS_CONST_CAST(float*, a->sun.transmittance), value.sun_transmittance);
        }

        if (!a->error && a->moon.found) {
            glm_vec3_copy(ECS_CONST_CAST(float*, a->moon.transmittance),
                value.moon_transmittance);
        }

        if (!a->error) {
            value.moon_illumination = a->moon_illumination;
        }

        bool same_error = a->error
            ? status->error && !strcmp(status->error, a->error)
            : !status->error;
        if (!same_error || value.moon_illumination != status->moon_illumination ||
            value.lut_version != status->lut_version ||
            ecs_os_memcmp(value.sun_transmittance, status->sun_transmittance, sizeof(vec3)) ||
            ecs_os_memcmp(value.moon_transmittance, status->moon_transmittance, sizeof(vec3)))
        {
            value.error = ECS_CONST_CAST(char*, a->error);
            ecs_set_ptr(it->stage, a->entity, AtmosphereStatus, &value);
        }
    }
}

/** Sum the AmbientLight of every scene. That of a Sector lights the sector alone
 * (box_portal_shade_ambient).
 *
 * @param world The world
 * @param l The state
 */
static void box_lights_collect_ambient(
    ecs_world_t *world,
    box_render_lights_t *l)
{
    ecs_iter_t it = ecs_query_iter(world, l->ambient);
    while (ecs_query_next(&it)) {
        const AmbientLight *a = ecs_field(&it, AmbientLight, 0);
        int32_t i, c;
        if (ecs_table_has_id(world, it.table, Sector)) {
            continue;
        }

        for (i = 0; i < it.count; i ++) {
            box_light_scene_t *s = box_lights_ensure(l, box_view_scene_field(&it, 1, i));
            const uint8_t sky[3] = { a[i].sky.r, a[i].sky.g, a[i].sky.b };
            const uint8_t ground[3] = { a[i].ground.r, a[i].ground.g, a[i].ground.b };
            float intensity = glm_max(a[i].intensity, 0.0f);
            s->has_ambient = true;
            for (c = 0; c < 3; c ++) {
                s->sky[c] += box_lights_srgb[sky[c]] * intensity;
                s->ground[c] += box_lights_srgb[ground[c]] * intensity;
            }
        }
    }
}

/** Mark the scenes that have LightBake in this frame, before their lights are collected.
 *
 * @param world The world
 * @param l The state
 */
static void box_lights_collect_bakes(
    ecs_world_t *world,
    box_render_lights_t *l)
{
    ecs_iter_t it = ecs_query_iter(world, l->bakes);
    while (ecs_query_next(&it)) {
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            box_lights_ensure(l, box_view_scene_field(&it, 1, i))->baking = true;
        }
    }
}

/** Create a light buffer on the backend.
 *
 * @param p The packet
 * @param handle Handle of the buffer
 * @param capacity Lights the buffer holds
 */
static void box_lights_buffer_create(
    box_render_packet_t *p,
    uint32_t handle,
    uint32_t capacity)
{
    box_render_buffer_desc_t *desc = box_render_packet_resource(p, BOX_RENDER_BUFFER,
        BOX_RENDER_CREATE, handle, sizeof(box_render_buffer_desc_t));
    desc->size = capacity * (uint32_t)sizeof(box_render_light_t);
    desc->usage = BOX_RENDER_BUFFER_STORAGE;
}

/** Send the buffer of the default sun when the backend does not have it.
 *
 * @param l The state
 * @param p The packet
 */
static void box_lights_send_default(
    box_render_lights_t *l,
    box_render_packet_t *p)
{
    box_render_light_t sun;
    if (l->default_sent) {
        goto done;
    }

    box_lights_default_sun(&sun);
    box_lights_buffer_create(p, BOX_LIGHTS_DEFAULT_BUFFER, 1);
    ecs_os_memcpy_t(box_render_packet_upload(p, BOX_LIGHTS_DEFAULT_BUFFER, 0,
        sizeof(box_render_light_t)), &sun, box_render_light_t);
    l->default_sent = true;
done:
    return;
}

/** Send the light buffer of a list when the backend lacks it or it changed.
 *
 * While a light of the list transitions the buffer uploads in every frame with the records
 * that patch it, and the list forgets what it sent, so the first frame after the transition
 * uploads the targets.
 *
 * @param l The state
 * @param s The list
 * @param p The packet
 */
void box_lights_send_list(
    box_render_lights_t *l,
    box_light_list_t *s,
    box_render_packet_t *p)
{
    int32_t count = ecs_vec_count(&s->lights);
    uint32_t size = (uint32_t)count * (uint32_t)sizeof(box_render_light_t);
    bool transitions = box_lights_list_transitions(l, s);
    if (!s->buffer) {
        s->buffer = box_render_handles_take(&l->buffers);
    }

    if (!s->capacity || (uint32_t)count > s->capacity) {
        s->capacity = BOX_LIGHTS_MIN_CAPACITY;
        while (s->capacity < (uint32_t)count) {
            s->capacity *= 2;
        }

        box_lights_buffer_create(p, s->buffer, s->capacity);
        ecs_vec_clear(&s->sent);
    } else if (!transitions && count == ecs_vec_count(&s->sent) &&
        !ecs_os_memcmp(ecs_vec_first(&s->lights), ecs_vec_first(&s->sent), (ecs_size_t)size))
    {
        goto done;
    }

    if (count) {
        ecs_os_memcpy(box_render_packet_upload(p, s->buffer, 0, size),
            ecs_vec_first(&s->lights), (ecs_size_t)size);
        l->stats.upload_bytes += size;
    }

    if (transitions) {
        box_lights_send_transitions(l, s, p,
            ecs_vec_last_t(&p->uploads, box_render_upload_t)->data);
        ecs_vec_clear(&s->sent);
        goto done;
    }

    ecs_vec_set_count_t(NULL, &s->sent, box_render_light_t, count);
    if (count) {
        ecs_os_memcpy(ecs_vec_first(&s->sent), ecs_vec_first(&s->lights), (ecs_size_t)size);
    }

done:
    return;
}

/** Destroy the light buffer of a list when it has one.
 *
 * @param l The state
 * @param list The list
 * @param p The packet, receives the destroy of the light buffer
 */
void box_lights_release(
    box_render_lights_t *l,
    box_light_list_t *list,
    box_render_packet_t *p)
{
    if (list->buffer) {
        box_render_packet_resource(p, BOX_RENDER_BUFFER, BOX_RENDER_DESTROY, list->buffer, 0);
        box_render_handles_release(&l->buffers, list->buffer);
        list->buffer = 0;
        list->capacity = 0;
        ecs_vec_clear(&list->sent);
    }
}

/** Release the lists of the captures in sectors that no capture asked for since the last extract.
 *
 * @param l The state
 * @param p The packet, receives the destroy of their light buffers
 */
static void box_lights_placed_sweep(
    box_render_lights_t *l,
    box_render_packet_t *p)
{
    int32_t i;
    for (i = ecs_vec_count(&l->placed) - 1; i >= 0; i --) {
        box_light_placed_t *e = ecs_vec_get_t(&l->placed, box_light_placed_t, i);
        if (e->used) {
            e->used = false;
            continue;
        }

        box_lights_release(l, &e->list, p);
        box_lights_list_fini(&e->list);
        ecs_vec_remove_t(&l->placed, box_light_placed_t, i);
    }
}

/** Remove the entry of a scene, moving the last entry into its place.
 *
 * @param l The state
 * @param p The packet, receives the destroy of the light buffers and the shadow atlas
 * @param index Index of the scene
 */
static void box_lights_remove(
    box_render_lights_t *l,
    box_render_packet_t *p,
    int32_t index)
{
    box_light_scene_t *s = ecs_vec_get_t(&l->scenes, box_light_scene_t, index);
    int32_t k, last = ecs_vec_count(&l->scenes) - 1;
    ecs_map_remove(&l->lookup, s->scene + 1);
    for (k = 0; k < BOX_LIGHTS_LISTS; k ++) {
        box_lights_release(l, &s->lists[k], p);
        box_lights_list_fini(&s->lists[k]);
    }

    box_lights_atlas_release(l, s, p);
    box_lights_atlas_fini(s);
    if (index != last) {
        *s = *ecs_vec_get_t(&l->scenes, box_light_scene_t, last);
        ecs_map_val_t *moved = ecs_map_get(&l->lookup, s->scene + 1);
        *moved = (ecs_map_val_t)index + 1;
    }

    ecs_vec_remove_last(&l->scenes);
}

/** Write the sector of every point and spot light the views and the captures of a portal-room
 * scene are lit with into the light.
 *
 * @param world The world
 * @param l The state
 */
static void box_lights_tag(
    const ecs_world_t *world,
    box_render_lights_t *l)
{
    int32_t i, k;
    for (i = 0; i < ecs_vec_count(&l->scenes); i ++) {
        box_light_scene_t *s = ecs_vec_get_t(&l->scenes, box_light_scene_t, i);
        for (k = 0; k < BOX_LIGHTS_LISTS; k ++) {
            box_render_portal_lights_tag(world, l->portals, s->scene, &s->lists[k].lights,
                &s->lists[k].entities);
        }
    }
}

/** Append the suns that shine through the warps of a scene to the lights of its views, with their
 * casters: the first of the outdoors, or that of the apart sector a warp stands in.
 *
 * @param world The world
 * @param l The state
 * @param index Index of the scene in the state
 */
static void box_lights_warp_suns(
    ecs_world_t *world,
    box_render_lights_t *l,
    int32_t index)
{
    box_light_scene_t *s = ecs_vec_get_t(&l->scenes, box_light_scene_t, index);
    int32_t i, count = s->root == s->scene && s->has_lights
        ? box_render_portal_lights_warps(l->portals)
        : 0;
    for (i = 0; i < count; i ++) {
        ecs_entity_t place = 0;
        if (!box_render_portal_lights_place(world, l->portals, s->scene, i, &place)) {
            continue;
        }

        int32_t own = place ? box_lights_find(l, place) : -1;
        const box_light_scene_t *from = own != -1
            ? ecs_vec_get_t(&l->scenes, box_light_scene_t, own)
            : s;
        const box_light_list_t *list = &(from->has_lights ? from : s)->lists[BOX_LIGHTS_VIEW];
        box_render_light_t sun;
        if (list->directional && box_render_portal_lights_sun(l->portals, s->scene, i,
            ecs_vec_first_t(&list->lights, box_render_light_t), &sun))
        {
            ecs_entity_t e = *ecs_vec_first_t(&list->entities, ecs_entity_t);
            *ecs_vec_append_t(NULL, &s->casters, box_light_caster_t) = (box_light_caster_t){
                .entity = e,
                .index = ecs_vec_count(&s->lists[BOX_LIGHTS_VIEW].lights),
                .resolution = BOX_LIGHTS_SUN_TILE,
                .range = sun.range,
                .point = true,
                .via = sun.via
            };
            box_lights_append(&s->lists[BOX_LIGHTS_VIEW], e,
                (LightBakeMode)*ecs_vec_first_t(&list->modes, uint8_t), &sun);
        }
    }
}

/** Take the point and spot lights the views of a scene are lit with through the warps they reach,
 * as lights at the end of the list, and their casters. The suns of the places the warps lead to
 * follow them.
 *
 * @param world The world
 * @param l The state
 */
static void box_lights_warp(
    ecs_world_t *world,
    box_render_lights_t *l)
{
    box_render_light_t warped[BOX_PORTAL_LIGHT_WARPS];
    int32_t i, j, k;
    for (i = 0; i < ecs_vec_count(&l->scenes); i ++) {
        box_light_scene_t *s = ecs_vec_get_t(&l->scenes, box_light_scene_t, i);
        box_light_list_t *list = &s->lists[BOX_LIGHTS_VIEW];
        int32_t count = ecs_vec_count(&list->lights), c = 0, casters = ecs_vec_count(&s->casters);
        for (j = (int32_t)list->directional; j < count; j ++) {
            int32_t warps = box_render_portal_lights_warp(l->portals, s->scene,
                ecs_vec_get_t(&list->lights, box_render_light_t, j), warped);
            while (c < casters && ecs_vec_get_t(&s->casters, box_light_caster_t, c)->index < j) {
                c ++;
            }

            for (k = 0; k < warps; k ++) {
                if (c < casters &&
                    ecs_vec_get_t(&s->casters, box_light_caster_t, c)->index == j)
                {
                    box_light_caster_t caster = *ecs_vec_get_t(&s->casters, box_light_caster_t, c);
                    caster.index = ecs_vec_count(&list->lights);
                    caster.via = warped[k].via;
                    *ecs_vec_append_t(NULL, &s->casters, box_light_caster_t) = caster;
                }

                box_lights_append(list, *ecs_vec_get_t(&list->entities, ecs_entity_t, j),
                    (LightBakeMode)*ecs_vec_get_t(&list->modes, uint8_t, j), &warped[k]);
            }
        }

        box_lights_warp_suns(world, l, i);
        list->warped = ecs_vec_count(&list->lights) - count;
    }
}

/** Get the lights of a list a view counts, all but those taken through a warp.
 *
 * @param list The list
 * @return The lights
 */
static int32_t box_lights_counted(
    const box_light_list_t *list)
{
    return ecs_vec_count(&list->lights) - list->warped;
}

/** Append the point and spot lights the views of a scene are lit with to the suns of its places,
 * as tagged and with their shadow records, so that they light both.
 *
 * @param l The state
 */
static void box_lights_places(
    box_render_lights_t *l)
{
    int32_t i, k;
    for (i = 0; i < ecs_vec_count(&l->scenes); i ++) {
        box_light_scene_t *s = ecs_vec_get_t(&l->scenes, box_light_scene_t, i);
        int32_t root = s->root != s->scene && s->has_lights ? box_lights_find(l, s->root) : -1;
        if (root == -1) {
            continue;
        }

        const box_light_list_t *list = &ecs_vec_get_t(&l->scenes, box_light_scene_t, root)
            ->lists[BOX_LIGHTS_VIEW];
        for (k = (int32_t)list->directional; k < ecs_vec_count(&list->lights); k ++) {
            box_lights_append(&s->lists[BOX_LIGHTS_VIEW],
                *ecs_vec_get_t(&list->entities, ecs_entity_t, k),
                (LightBakeMode)*ecs_vec_get_t(&list->modes, uint8_t, k),
                ecs_vec_get_t(&list->lights, box_render_light_t, k));
        }

        s->lists[BOX_LIGHTS_VIEW].warped = list->warped;
    }
}

/** Send the light buffers of the scenes and drop the scenes that lost their lights, ambient
 * and LightBake. The capture, mixed and baked lists have a buffer only while they are split
 * off, the baked list only while it holds a light.
 *
 * @param l The state
 * @param p The packet
 */
static void box_lights_send(
    box_render_lights_t *l,
    box_render_packet_t *p)
{
    int32_t i, k;
    for (i = ecs_vec_count(&l->scenes) - 1; i >= 0; i --) {
        box_light_scene_t *s = ecs_vec_get_t(&l->scenes, box_light_scene_t, i);
        if (!s->has_lights && !s->has_ambient && !s->baking && !s->atmos.entity) {
            box_lights_remove(l, p, i);
            continue;
        }

        box_render_redraw_scope_t scope = box_render_redraw_push(
            p, BOX_RENDER_REDRAW_SCENE, s->scene);
        for (k = 0; k < BOX_LIGHTS_LISTS; k ++) {
            box_light_list_t *list = &s->lists[k];
            bool used = (s->has_lights || s->atmos_unlit) && (k == BOX_LIGHTS_VIEW ||
                (s->split && (k != BOX_LIGHTS_BAKED || ecs_vec_count(&list->lights))));
            if (used) {
                box_lights_send_list(l, list, p);
            } else {
                box_lights_release(l, list, p);
            }
        }

        box_render_redraw_pop(p, scope);

        if (s->has_lights && s->root == s->scene) {
            l->stats.scenes ++;
            l->stats.lights += box_lights_counted(&s->lists[BOX_LIGHTS_VIEW]);
        }
    }
}

/** Find the place whose suns light a view: the apart sector its eye is in, when that has any and
 * the LightSettings of the view name no other scene.
 *
 * @param l The state
 * @param v The view
 * @return The place, NULL when the lights of the scene light the view
 */
static box_light_scene_t* box_lights_view_place(
    box_render_lights_t *l,
    const box_render_view_t *v)
{
    int32_t index = v->place != v->scene && v->light_settings.scene == v->scene
        ? box_lights_find(l, v->place)
        : -1;
    box_light_scene_t *result = index != -1
        ? ecs_vec_get_t(&l->scenes, box_light_scene_t, index)
        : NULL;

    return result && result->has_lights ? result : NULL;
}

/** Give every view of the packet the lights and the ambient light of its scene, with the suns of
 * the place its eye is in when that has its own.
 *
 * @param world The world
 * @param l The state
 * @param p The packet
 */
static void box_lights_views(
    ecs_world_t *world,
    box_render_lights_t *l,
    box_render_packet_t *p)
{
    int32_t i, count = ecs_vec_count(&p->views);
    for (i = 0; i < count; i ++) {
        box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
        box_render_view_lights_t *out = &v->lights;
        int32_t index = box_lights_find(l, v->light_settings.scene);
        box_light_scene_t *s = index != -1
            ? ecs_vec_get_t(&l->scenes, box_light_scene_t, index)
            : NULL;
        box_light_scene_t *place = box_lights_view_place(l, v);
        box_light_scene_t *lit = place ? place : s;
        out->enabled = !v->impostor && (!v->view || v->light_settings.enabled);
        out->apart = place != NULL;
        ecs_os_memset_t(&out->cookie, 0, box_render_view_cookie_t);
        const box_light_list_t *list = lit ? &lit->lists[BOX_LIGHTS_VIEW] : NULL;
        if (lit && (lit->has_lights || lit->atmos_unlit)) {
            out->buffer = list->buffer;
            out->directional = list->directional;
            out->count = (uint32_t)box_lights_counted(list);
            if (list->directional) {
                box_render_light_t *sun = ecs_vec_first_t(&list->lights, box_render_light_t);
                glm_vec3_copy(sun->position, out->sun);
                glm_vec3_copy(sun->color, out->sun_color);
                box_render_cookie_resolve(world,
                    *ecs_vec_first_t(&list->entities, ecs_entity_t), p->game_time,
                    p->effect_time, &out->cookie);
                if (out->cookie.projection == BOX_RENDER_COOKIE_CLOUDS) {
                    box_render_packet_use(p, BOX_RENDER_SHADER_CLOUD_COOKIE);
                }
            }
        } else {
            box_lights_send_default(l, p);
            out->buffer = BOX_LIGHTS_DEFAULT_BUFFER;
            out->directional = 1;
            out->count = 1;
            glm_vec3_copy(ECS_CONST_CAST(float*, box_lights_sun), out->sun);
            glm_vec3_scale(ECS_CONST_CAST(float*, box_lights_sun_color), GLM_PIf,
                out->sun_color);
        }

        if (s && s->has_ambient) {
            glm_vec3_copy(s->sky, out->ambient_sky);
            glm_vec3_copy(s->ground, out->ambient_ground);
        } else {
            glm_vec3_copy(ECS_CONST_CAST(float*, box_lights_sky), out->ambient_sky);
            glm_vec3_copy(ECS_CONST_CAST(float*, box_lights_ground), out->ambient_ground);
        }

        out->ambient_sky[3] = 0.0f;
        out->ambient_ground[3] = 0.0f;
        box_render_portal_lights_view(world, l->portals, p, i,
            out->buffer == BOX_LIGHTS_DEFAULT_BUFFER ? NULL : &list->lights,
            out->directional ? out->sun : NULL);
    }
}

/** Forget what an earlier backend received, so every buffer is created again.
 *
 * @param l The state
 */
static void box_lights_reset_backend(
    box_render_lights_t *l)
{
    int32_t i, k;
    for (i = 0; i < ecs_vec_count(&l->scenes); i ++) {
        box_light_scene_t *s = ecs_vec_get_t(&l->scenes, box_light_scene_t, i);
        for (k = 0; k < BOX_LIGHTS_LISTS; k ++) {
            s->lists[k].capacity = 0;
            ecs_vec_clear(&s->lists[k].sent);
        }

        s->atlas.resolution = 0;
        s->atlas.buffer = false;
        ecs_vec_clear(&s->atlas.sent);
        ecs_vec_clear(&s->atlas.known);
    }

    for (i = 0; i < ecs_vec_count(&l->placed); i ++) {
        box_light_list_t *list = &ecs_vec_get_t(&l->placed, box_light_placed_t, i)->list;
        list->capacity = 0;
        ecs_vec_clear(&list->sent);
    }

    l->default_sent = false;
}

/** Collect the lights of every scene, send the changed light buffers and light the views.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractLights(
    ecs_iter_t *it)
{
    box_render_lights_t *l = it->ctx;
    ecs_world_t *world = it->world;
    box_render_packet_t *p = box_render_packet(world);
    if (p->generation != l->generation) {
        box_lights_reset_backend(l);
        l->generation = p->generation;
    }

    ecs_os_memset_t(&l->stats, 0, box_render_lights_stats_t);
    box_dvec3_copy(p->origin, l->origin);
    box_lights_reset(l);
    box_lights_placed_sweep(l, p);
    box_lights_collect_bakes(world, l);
    box_lights_collect_atmospheres(world, l);
    box_lights_collect_times(world, l);
    box_lights_cull_views(world, l, p);
    box_render_portal_lights_begin(world, l->portals, p);
    box_lights_collect(world, l, l->directional, 0);
    box_lights_collect(world, l, l->point, 1);
    box_lights_collect(world, l, l->spot, 2);
    box_lights_collect_leaving(world, l);
    box_lights_atmos_unlit(l);
    box_lights_atmos_moonlight(l);
    box_lights_collect_ambient(world, l);
    box_lights_tag(world, l);
    box_lights_warp(world, l);
    box_lights_shadows(world, l, p);
    box_lights_places(l);
    box_lights_send(l, p);
    box_lights_views(world, l, p);
    box_lights_atmos_status(it, l);
    RenderStatus *status = ecs_singleton_get_mut(world, RenderStatus);
    if (status) {
        status->shadow_tiles = l->stats.shadow_tiles;
        status->shadow_dropped = l->stats.shadow_dropped;
    }
}

/** Free the state of the light extract.
 *
 * @param ctx The state
 */
static void box_lights_free(
    void *ctx)
{
    box_render_lights_t *l = ctx;
    int32_t i, k;
    for (i = 0; i < ecs_vec_count(&l->scenes); i ++) {
        box_light_scene_t *s = ecs_vec_get_t(&l->scenes, box_light_scene_t, i);
        for (k = 0; k < BOX_LIGHTS_LISTS; k ++) {
            box_lights_list_fini(&s->lists[k]);
        }

        box_lights_atlas_fini(s);
    }

    for (i = 0; i < ecs_vec_count(&l->placed); i ++) {
        box_lights_list_fini(&ecs_vec_get_t(&l->placed, box_light_placed_t, i)->list);
    }

    ecs_vec_fini_t(NULL, &l->placed, box_light_placed_t);
    ecs_vec_fini_t(NULL, &l->scenes, box_light_scene_t);
    box_render_handles_fini(&l->buffers);
    box_render_handles_fini(&l->atlas_handles);
    ecs_vec_fini_t(NULL, &l->requests, box_render_shadow_request_t);
    ecs_vec_fini_t(NULL, &l->order, box_render_shadow_order_t);
    ecs_vec_fini_t(NULL, &l->beyond, box_render_shadow_tile_t);
    ecs_vec_fini_t(NULL, &l->places, box_render_shadow_place_t);
    ecs_vec_fini_t(NULL, &l->candidates, int32_t);
    ecs_vec_fini_t(NULL, &l->views, int32_t);
    ecs_vec_fini_t(NULL, &l->cull_views, box_light_cull_view_t);
    box_render_portal_lights_free(l->portals);
    ecs_map_fini(&l->lookup);
    ecs_os_free(l);
}

/** Create a query of a component and the scene of its entity.
 *
 * @param world The world
 * @param component The component
 * @param name The name of the query entity
 * @return The query, with the component and Scene(self|up)
 */
static ecs_query_t* box_lights_scene_query(
    ecs_world_t *world,
    ecs_entity_t component,
    const char *name)
{
    return ecs_query(world, {
        .entity = ecs_entity(world, { .name = name }),
        .terms = {
            { .id = component, .inout = EcsIn },
            {
                .id = ecs_id(Scene),
                .src.id = EcsSelf | EcsUp,
                .trav = EcsChildOf,
                .inout = EcsInOutNone,
                .oper = EcsOptional
            }
        },
        .cache_kind = EcsQueryCacheAuto
    });
}

/** Create the query of one kind of light.
 *
 * A point or spot light without a WorldTransform has no place in the world and is not
 * extracted. A directional light has a direction and no place: without a WorldTransform it
 * takes the direction of the identity transform.
 *
 * @param world The world
 * @param light The light component
 * @param name The name of the query entity
 * @param placed Whether the light needs a WorldTransform
 * @return The query, with the light, WorldTransform, Rgb and Scene(self|up)
 */
static ecs_query_t* box_lights_query(
    ecs_world_t *world,
    ecs_entity_t light,
    const char *name,
    bool placed)
{
    return ecs_query(world, {
        .entity = ecs_entity(world, { .name = name }),
        .terms = {
            { .id = light, .inout = EcsIn },
            {
                .id = ecs_id(WorldTransform),
                .inout = EcsIn,
                .oper = placed ? EcsAnd : EcsOptional
            },
            { .id = ecs_id(Rgb), .inout = EcsIn, .oper = EcsOptional },
            {
                .id = ecs_id(Scene),
                .src.id = EcsSelf | EcsUp,
                .trav = EcsChildOf,
                .inout = EcsInOutNone,
                .oper = EcsOptional
            }
        },
        .cache_kind = EcsQueryCacheAuto
    });
}

void box_render_lights_init(
    ecs_world_t *world)
{
    box_render_lights_t *l = ecs_os_calloc_t(box_render_lights_t);
    box_lights_table_init();
    ecs_vec_init_t(NULL, &l->scenes, box_light_scene_t, 0);
    ecs_vec_init_t(NULL, &l->placed, box_light_placed_t, 0);
    box_render_handles_init(&l->buffers, BOX_LIGHTS_DEFAULT_BUFFER + 1);
    box_render_handles_init(&l->atlas_handles, BOX_RENDER_BUFFER_SHADOW_FIRST);
    ecs_vec_init_t(NULL, &l->requests, box_render_shadow_request_t, 0);
    ecs_vec_init_t(NULL, &l->order, box_render_shadow_order_t, 0);
    ecs_vec_init_t(NULL, &l->beyond, box_render_shadow_tile_t, 0);
    ecs_vec_init_t(NULL, &l->places, box_render_shadow_place_t, 0);
    ecs_vec_init_t(NULL, &l->candidates, int32_t, 0);
    ecs_vec_init_t(NULL, &l->views, int32_t, 0);
    ecs_vec_init_t(NULL, &l->cull_views, box_light_cull_view_t, 0);
    l->portals = box_render_portal_lights_new();
    ecs_map_init(&l->lookup, NULL);
    l->directional = box_lights_query(world, ecs_id(DirectionalLight), "DirectionalLights",
        false);
    l->point = box_lights_query(world, ecs_id(PointLight), "PointLights", true);
    l->spot = box_lights_query(world, ecs_id(SpotLight), "SpotLights", true);
    l->ambient = box_lights_scene_query(world, ecs_id(AmbientLight), "AmbientLights");
    l->bakes = box_lights_scene_query(world, ecs_id(LightBake), "LightBakes");
    l->atlases = box_lights_scene_query(world, ecs_id(ShadowAtlas), "ShadowAtlases");
    l->transitions = box_render_transitions_get(world);

    ECS_COMPONENT_DEFINE(world, RenderLights);
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.Lights" }),
        .phase = RenderExtract,
        .run = BoxRenderExtractLights,
        .ctx = l
    });
    box_state_hooks(world, RenderLights, box_lights_free);
    ecs_singleton_set(world, RenderLights, { l });
}

void box_render_lights_stats(
    const ecs_world_t *world,
    box_render_lights_stats_t *stats)
{
    const box_render_lights_t *l = box_state(world, RenderLights);
    ecs_os_memset_t(stats, 0, box_render_lights_stats_t);
    if (l) {
        *stats = l->stats;
    }
}

const void* box_render_lights_state(
    const ecs_world_t *world)
{
    return box_state(world, RenderLights);
}

void box_render_lights_up(
    const ecs_world_t *world,
    ecs_entity_t scene,
    const box_sector_index_t *index,
    int32_t sector,
    const float *point,
    vec3 out)
{
    box_render_lights_t *l = ECS_CONST_CAST(box_render_lights_t*, box_render_lights_state(world));
    int32_t k, at = l ? box_lights_find(l, scene) : -1;
    vec3 ground;
    box_portal_shade_ambient(world,
        ecs_vec_get_t(&index->sectors, box_sector_t, sector)->entity, out, ground);
    if (at == -1) {
        goto done;
    }

    const box_light_list_t *list = &ecs_vec_get_t(&l->scenes, box_light_scene_t, at)
        ->lists[BOX_LIGHTS_VIEW];
    for (k = (int32_t)list->directional; k < box_lights_counted(list); k ++) {
        const box_render_light_t *light = ecs_vec_get_t(&list->lights, box_render_light_t, k);
        vec3 way;
        glm_vec3_sub(ECS_CONST_CAST(float*, light->position), ECS_CONST_CAST(float*, point), way);
        float dist = glm_max(glm_vec3_norm(way), BOX_LIGHTS_MIN_DISTANCE);
        if (light->sector && light->sector != (uint32_t)sector + 1u) {
            continue;
        }

        glm_vec3_scale(way, 1.0f / dist, way);
        float ratio = dist / glm_max(light->range, BOX_LIGHTS_MIN_RANGE);
        float window = glm_clamp(1.0f - ratio * ratio * ratio * ratio, 0.0f, 1.0f);
        float cone = glm_clamp(light->spot_offset - light->spot_scale *
            glm_vec3_dot(way, ECS_CONST_CAST(float*, light->direction)), 0.0f, 1.0f);
        float falloff = window * cone / dist;
        glm_vec3_muladds(ECS_CONST_CAST(float*, light->color),
            falloff * falloff * glm_max(way[1], 0.0f) / GLM_PIf, out);
    }

done:
    return;
}

bool box_render_shadow_cache(
    ecs_world_t *world,
    bool enabled)
{
    box_render_lights_t *l = ECS_CONST_CAST(box_render_lights_t*,
        box_render_lights_state(world));
    if (l) {
        l->uncached = !enabled;
    }

    return l != NULL;
}

void box_render_lights_atmosphere(
    ecs_world_t *world)
{
    box_render_lights_t *l = ECS_CONST_CAST(box_render_lights_t*,
        box_render_lights_state(world));
    if (l && !l->atmospheres) {
        l->atmospheres = box_lights_scene_query(
            world, ecs_id(Atmosphere), "LightAtmospheres");
    }
}

bool box_render_lights_atmos_sun(
    const void *state,
    ecs_entity_t scene,
    float *direction,
    float *color)
{
    const box_render_lights_t *l = state;
    int32_t index = l ? box_lights_find(ECS_CONST_CAST(box_render_lights_t*, l), scene) : -1;
    const box_light_scene_t *s = index != -1
        ? ecs_vec_get_t(&l->scenes, box_light_scene_t, index)
        : NULL;
    bool result = s && s->atmos.entity && !s->atmos.error && s->atmos.sun.found;
    if (result) {
        glm_vec3_copy(ECS_CONST_CAST(float*, s->atmos.sun.direction), direction);
        glm_vec3_copy(ECS_CONST_CAST(float*, s->atmos.sun.color), color);
    }

    return result;
}

bool box_render_lights_planet_sun(
    const void *state,
    ecs_entity_t scene,
    ecs_entity_t light,
    float *direction,
    float *color)
{
    const box_render_lights_t *l = state;
    int32_t i, index = l ? box_lights_find(ECS_CONST_CAST(box_render_lights_t*, l), scene) : -1;
    const ecs_vec_t *suns = index != -1
        ? &ecs_vec_get_t(&l->scenes, box_light_scene_t, index)->suns : NULL;
    bool result = false;
    for (i = 0; suns && !result && i < ecs_vec_count(suns); i ++) {
        const box_light_sun_t *sun = ecs_vec_get_t(suns, box_light_sun_t, i);
        result = !light || sun->entity == light;
        if (result) {
            glm_vec3_copy(ECS_CONST_CAST(float*, sun->light.position), direction);
            glm_vec3_copy(ECS_CONST_CAST(float*, sun->light.color), color);
        }
    }

    return result;
}

bool box_render_lights_atmos_moon(
    const void *state,
    ecs_entity_t scene,
    float *direction,
    float *color,
    float *illumination)
{
    const box_render_lights_t *l = state;
    int32_t index = l ? box_lights_find(ECS_CONST_CAST(box_render_lights_t*, l), scene) : -1;
    const box_light_scene_t *s = index != -1
        ? ecs_vec_get_t(&l->scenes, box_light_scene_t, index)
        : NULL;
    bool result = s && s->atmos.entity && !s->atmos.error && s->atmos.moon.found;
    if (result) {
        glm_vec3_copy(ECS_CONST_CAST(float*, s->atmos.moon.direction), direction);
        glm_vec3_copy(ECS_CONST_CAST(float*, s->atmos.moon.color), color);
        *illumination = s->atmos.moon_illumination;
    }

    return result;
}

bool box_render_lights_atmos_main(
    const void *state,
    ecs_entity_t scene,
    float *direction,
    float *color,
    float *fade,
    bool *moon)
{
    const box_render_lights_t *l = state;
    int32_t index = l ? box_lights_find(ECS_CONST_CAST(box_render_lights_t*, l), scene) : -1;
    const box_light_scene_t *s = index != -1
        ? ecs_vec_get_t(&l->scenes, box_light_scene_t, index)
        : NULL;
    const box_light_atmos_t *a = s && s->atmos.entity && !s->atmos.error ? &s->atmos : NULL;
    const box_light_atmos_light_t *light = NULL;
    if (a && a->sun.found) {
        light = &a->sun;
    }

    if (a && a->moon.found && (!light ||
        glm_luminance(ECS_CONST_CAST(float*, a->moon.attenuated)) >
        glm_luminance(ECS_CONST_CAST(float*, a->sun.attenuated))))
    {
        light = &a->moon;
    }

    if (light) {
        glm_vec3_copy(ECS_CONST_CAST(float*, light->direction), direction);
        glm_vec3_copy(ECS_CONST_CAST(float*, light->attenuated), color);
        *fade = light->fade;
        *moon = light == &a->moon;
    }

    return light != NULL;
}

uint32_t box_render_lights_atlas(
    const void *state,
    ecs_entity_t scene,
    uint32_t *handle)
{
    const box_render_lights_t *l = state;
    int32_t index = l ? box_lights_find(ECS_CONST_CAST(box_render_lights_t*, l), scene) : -1;
    const box_light_scene_t *s = index != -1
        ? ecs_vec_get_t(&l->scenes, box_light_scene_t, index)
        : NULL;
    uint32_t result = s ? (uint32_t)ecs_vec_count(&s->atlas.records) : 0;
    *handle = result ? s->atlas.handle : 0;

    return result;
}

void box_render_lights_time_of_day(
    ecs_world_t *world)
{
    box_render_lights_t *l = ECS_CONST_CAST(box_render_lights_t*,
        box_render_lights_state(world));
    if (l && !l->times) {
        l->times = box_lights_scene_query(world, ecs_id(TimeOfDay), "TimesOfDay");
    }
}

/** Write the buffer, the counts and the first directional light of a list.
 *
 * @param list The list
 * @param out Receives them, the ambient is kept
 */
void box_lights_list_view(
    const box_light_list_t *list,
    box_render_view_lights_t *out)
{
    out->buffer = list->buffer;
    out->directional = list->directional;
    out->count = (uint32_t)box_lights_counted(list);
    glm_vec3_zero(out->sun);
    glm_vec3_zero(out->sun_color);
    if (list->directional) {
        const box_render_light_t *sun = ecs_vec_first_t(&list->lights, box_render_light_t);
        glm_vec3_copy(ECS_CONST_CAST(float*, sun->position), out->sun);
        glm_vec3_copy(ECS_CONST_CAST(float*, sun->color), out->sun_color);
    }
}

void box_bake_scene_lights(
    const void *state,
    ecs_entity_t scene,
    const box_render_view_lights_t *view,
    box_bake_lights_t *out)
{
    const box_render_lights_t *l = state;
    int32_t index = l ? box_lights_find(ECS_CONST_CAST(box_render_lights_t*, l), scene) : -1;
    const box_light_scene_t *s = index != -1
        ? ecs_vec_get_t(&l->scenes, box_light_scene_t, index)
        : NULL;
    const box_light_list_t *capture = NULL;
    ecs_os_memset_t(out, 0, box_bake_lights_t);
    out->first = *view;
    out->later = *view;
    if (!s || !s->baking) {
        goto done;
    }

    capture = &s->lists[s->split ? BOX_LIGHTS_CAPTURE : BOX_LIGHTS_VIEW];
    out->count = box_lights_counted(capture);
    out->lights = ecs_vec_first(&capture->lights);
    out->entities = ecs_vec_first(&capture->entities);
    out->modes = ecs_vec_first(&capture->modes);
    if (s->has_lights && s->split) {
        const box_light_list_t *baked = &s->lists[BOX_LIGHTS_BAKED];
        box_lights_list_view(capture, &out->first);
        box_lights_list_view(&s->lists[BOX_LIGHTS_MIXED], &out->later);
        out->baked = baked->buffer;
        out->baked_count = (uint32_t)ecs_vec_count(&baked->lights);
        out->baked_directional = baked->directional;
    }

done:
    return;
}

/** Get a list of a scene without the lights of the sectors a place does not show, sent once per
 * frame.
 *
 * @param l The state
 * @param p The packet
 * @param s The scene
 * @param kind The list
 * @param place The place
 * @param sun Whether it holds the directional lights
 * @return The list, valid until the next call
 */
static const box_light_list_t* box_lights_placed(
    box_render_lights_t *l,
    box_render_packet_t *p,
    const box_light_scene_t *s,
    box_light_list_kind_t kind,
    const box_render_place_t *place,
    bool sun)
{
    const box_light_list_t *from = &s->lists[kind];
    box_light_placed_t *e = NULL;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&l->placed) && !e; i ++) {
        box_light_placed_t *at = ecs_vec_get_t(&l->placed, box_light_placed_t, i);
        e = at->scene == s->scene && at->kind == kind && at->key == place->key && at->sun == sun
            ? at
            : NULL;
    }

    if (!e) {
        e = ecs_vec_append_t(NULL, &l->placed, box_light_placed_t);
        *e = (box_light_placed_t){ .scene = s->scene, .kind = kind, .key = place->key, .sun = sun };
        box_lights_list_init(&e->list);
    }

    if (e->used) {
        goto done;
    }

    e->used = true;
    box_lights_list_clear(&e->list);
    for (i = 0; i < box_lights_counted(from); i ++) {
        const box_render_light_t *light = ecs_vec_get_t(&from->lights, box_render_light_t, i);
        if (light->range > 0
            ? box_render_place_shows(p, place, (int32_t)light->sector - 1)
            : sun)
        {
            box_lights_append(&e->list, *ecs_vec_get_t(&from->entities, ecs_entity_t, i),
                (LightBakeMode)*ecs_vec_get_t(&from->modes, uint8_t, i), light);
        }
    }

    box_lights_send_list(l, &e->list, p);
done:
    return &e->list;
}

void box_bake_place_lights(
    const void *state,
    box_render_packet_t *p,
    ecs_entity_t scene,
    const box_render_place_t *place,
    box_bake_lights_t *out)
{
    box_render_lights_t *l = ECS_CONST_CAST(box_render_lights_t*, state);
    int32_t index = l && place->key ? box_lights_find(l, scene) : -1;
    const box_light_scene_t *s = index != -1
        ? ecs_vec_get_t(&l->scenes, box_light_scene_t, index)
        : NULL;
    const box_light_list_t *list;
    if (!s || !s->baking || !s->has_lights) {
        goto done;
    }

    list = box_lights_placed(l, p, s, s->split ? BOX_LIGHTS_CAPTURE : BOX_LIGHTS_VIEW, place, true);
    box_lights_list_view(list, &out->first);
    out->count = ecs_vec_count(&list->lights);
    out->lights = ecs_vec_first(&list->lights);
    out->entities = ecs_vec_first(&list->entities);
    out->modes = ecs_vec_first(&list->modes);
    if (s->split) {
        list = box_lights_placed(l, p, s, BOX_LIGHTS_MIXED, place, true);
        box_lights_list_view(list, &out->later);
        list = box_lights_placed(l, p, s, BOX_LIGHTS_BAKED, place, true);
        out->baked = list->buffer;
        out->baked_count = (uint32_t)ecs_vec_count(&list->lights);
        out->baked_directional = list->directional;
    } else {
        box_lights_list_view(list, &out->later);
    }

done:
    return;
}

void box_bake_place_view_lights(
    const ecs_world_t *world,
    const void *state,
    box_render_packet_t *p,
    ecs_entity_t scene,
    ecs_entity_t sector,
    const box_render_place_t *place,
    box_render_view_lights_t *out)
{
    box_render_lights_t *l = ECS_CONST_CAST(box_render_lights_t*, state);
    bool apart = sector && ecs_has_id(world, sector, SectorApart), sun = true;
    int32_t index = l && apart ? box_lights_find(l, sector) : -1;
    const box_light_scene_t *s = index != -1
        ? ecs_vec_get_t(&l->scenes, box_light_scene_t, index)
        : NULL;
    if (!l || !place->key) {
        goto done;
    }

    if (!s || !s->has_lights) {
        const SectorLight *light = apart ? ecs_get(world, sector, SectorLight) : NULL;
        sun = !apart || (light && light->sun > 0);
        index = box_lights_find(l, scene);
        s = index != -1 ? ecs_vec_get_t(&l->scenes, box_light_scene_t, index) : NULL;
    }

    if (s && s->has_lights) {
        box_lights_list_view(box_lights_placed(l, p, s, BOX_LIGHTS_VIEW, place, sun), out);
    } else if (!sun) {
        out->directional = 0;
        out->count = 0;
        glm_vec3_zero(out->sun);
        glm_vec3_zero(out->sun_color);
    }

done:
    return;
}

void box_bake_view_lights(
    const void *state,
    ecs_entity_t scene,
    box_bake_light_set_t *out)
{
    const box_render_lights_t *l = state;
    int32_t index = l ? box_lights_find(ECS_CONST_CAST(box_render_lights_t*, l), scene) : -1;
    const box_light_scene_t *s = index != -1
        ? ecs_vec_get_t(&l->scenes, box_light_scene_t, index)
        : NULL;
    ecs_os_memset_t(out, 0, box_bake_light_set_t);
    if (s && s->has_lights) {
        const box_light_list_t *list = &s->lists[BOX_LIGHTS_VIEW];
        out->count = box_lights_counted(list);
        out->lights = ecs_vec_first(&list->lights);
        out->entities = ecs_vec_first(&list->entities);
        out->modes = ecs_vec_first(&list->modes);
    }
}
