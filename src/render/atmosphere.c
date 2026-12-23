/**
 * @file render/atmosphere.c
 * @brief Keeps the transmittance and multi scattering LUTs of every scene with an Atmosphere and
 * gives the views of those scenes the inputs of their sky view and aerial perspective.
 *
 * The LUTs are a BOX_RENDER_ATMOSPHERE per scene and per valid PlanetAtmosphere, built again only
 * when their medium changes; the sun, the colors and the cameras only reach the per view passes,
 * and the lit views of the scene of a planet draw its shell.
 *
 * The entity of the LUTs is also an environment source: its sky goes into the cubemap of its
 * Environment as a BOX_RENDER_ATMOSPHERE_ENVIRONMENT, throttled to the changes that show. Its
 * CloudLayers, at most BOX_CLOUD_LAYER_MAX by entity id, reach the sky and that cubemap.
 */

#include "environment.h"
#include "lights.h"
#include "packet_atmosphere.h"
#include "packet_light.h"
#include "atmosphere.h"
#include "render_test.h"
#include "shadows.h"
#include "portal_marks.h"

#include "../atmosphere/atmosphere.h"
#include "../texture/texture.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/** First handle of the LUTs of an atmosphere */
#define BOX_ATMOS_HANDLE_FIRST (1)

/** A CloudLayer of a scene in this frame */
typedef struct box_atmos_cloud_t {
    ecs_entity_t entity;    /**< Entity with the CloudLayer */
    CloudLayer value;       /**< Its values */
    float offset[2];        /**< Its offset at the total time, wrapped to [0, size) */
    double drift[2];        /**< Its offset at the total time, wrapped to [0,
                             *   BOX_RENDER_CLOUD_WEATHER_TILES size) */
} box_atmos_cloud_t;

/** A BOX_RENDER_ATMOSPHERE, the LUTs of an Atmosphere or a PlanetAtmosphere */
typedef struct box_atmos_luts_t {
    uint32_t handle;        /**< Handle of the BOX_RENDER_ATMOSPHERE */
    bool sent;              /**< The backend has the LUTs */
    bool seen;              /**< Their component is valid in this frame */
    int32_t version;        /**< lut_version of the last build */
    AtmosphereMedium medium; /**< Medium of the last build */
    box_render_atmosphere_desc_t key; /**< That medium as the LUT passes read it */
} box_atmos_luts_t;

/** The LUTs of the atmosphere of a scene, or of an apart sector of it that has its own
 * (box_sector_place) */
typedef struct box_atmos_scene_t {
    box_atmos_luts_t luts;  /**< The LUTs */
    ecs_entity_t scene;     /**< Scene root, 0 for the default scene, or the apart sector */
    ecs_entity_t entity;    /**< Entity with the Atmosphere the LUTs are built from */
    Atmosphere value;       /**< Values of the Atmosphere in this frame */
    bool env_sent;          /**< The sky was rendered into the environment of env_entity */
    ecs_entity_t env_entity; /**< Entity whose environment the sky was last rendered into */
    uint32_t env_handle;    /**< Handle of the cubemap it was rendered into */
    box_render_atmosphere_desc_t env_key; /**< Medium of that render */
    box_render_atmosphere_env_t env; /**< Inputs of that render */
    box_atmos_cloud_t clouds[BOX_CLOUD_LAYER_MAX]; /**< Cloud layers of this frame by ascending
                             *   altitude */
    int32_t cloud_count;    /**< Layers in clouds */
} box_atmos_scene_t;

/** Private component of a PlanetAtmosphere with its LUTs, added with it */
typedef struct RenderPlanetAtmosphere {
    box_atmos_luts_t luts;  /**< The LUTs, handle 0 while the planet has none */
    int32_t generation;     /**< Generation of the packets luts.sent is of */
} RenderPlanetAtmosphere;

static ECS_COMPONENT_DECLARE(RenderPlanetAtmosphere);

/** LUTs whose PlanetAtmosphere went away, destroyed and their handle released by the next
 * extract */
typedef struct box_atmos_released_t {
    uint32_t handle;        /**< Handle of the LUTs */
    int32_t generation;     /**< Generation of the packets the backend had them in, 0 when it
                             *   never had them */
} box_atmos_released_t;

/** A valid PlanetAtmosphere in this frame */
typedef struct box_atmos_planet_t {
    box_atmos_luts_t luts;  /**< Its LUTs as of this frame */
    ecs_entity_t entity;    /**< Entity with the PlanetAtmosphere */
    ecs_entity_t scene;     /**< Its scene root, 0 for the default scene */
    ecs_entity_t place;     /**< The place whose sun lights it (box_sector_place), before that of
                             *   its scene */
    PlanetAtmosphere value; /**< Values of the PlanetAtmosphere in this frame */
    float center[3];        /**< Position of the entity in this frame relative to the render
                             *   origin */
    float scale;            /**< Uniform world scale of the entity in this frame */
} box_atmos_planet_t;

/** A planet shell a view sees, by its distance from the camera */
typedef struct box_atmos_planet_order_t {
    float distance;         /**< Distance of the center from the camera */
    int32_t index;          /**< Index of the planet in the planets of the state */
} box_atmos_planet_order_t;

/** Main thread state of the atmosphere extract */
typedef struct box_render_atmos_t {
    ecs_query_t *atmospheres;   /**< Atmosphere and Scene(self|up), NULL without box.atmosphere */
    ecs_query_t *clouds;        /**< CloudLayer and Scene(self|up), NULL without box.atmosphere */
    bool clouds_warned;         /**< A scene had more than BOX_CLOUD_LAYER_MAX layers */
    ecs_vec_t scenes;           /**< box_atmos_scene_t */
    ecs_query_t *planets;       /**< PlanetAtmosphere, WorldTransform and Scene(self|up), NULL
                                 *   without box.atmosphere */
    ecs_vec_t planet_luts;      /**< box_atmos_planet_t, the valid planets of this frame */
    ecs_vec_t released;         /**< box_atmos_released_t, LUTs of removed planets */
    ecs_vec_t planet_order;     /**< box_atmos_planet_order_t, scratch: the planets of a view */
    box_render_handles_t handles; /**< Handles of the BOX_RENDER_ATMOSPHERE */
    int32_t generation;         /**< Generation of the packets the state was sent with */
} box_render_atmos_t;

/** Singleton that owns the state of the atmosphere extract */
typedef struct RenderAtmosphere {
    box_render_atmos_t *state; /**< The state */
} RenderAtmosphere;

static ECS_COMPONENT_DECLARE(RenderAtmosphere);

/** Get the state of the atmosphere extract of a world.
 *
 * @param world The world
 * @return The state, NULL without the extract
 */
static box_render_atmos_t* box_atmos_state(
    const ecs_world_t *world)
{
    return box_state(world, RenderAtmosphere);
}

/** Find the LUTs of a scene.
 *
 * @param a The state
 * @param scene The scene root
 * @return The LUTs, NULL when the scene has none
 */
static box_atmos_scene_t* box_atmos_find(
    const box_render_atmos_t *a,
    ecs_entity_t scene)
{
    box_atmos_scene_t *result = NULL;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&a->scenes); i ++) {
        box_atmos_scene_t *s = ecs_vec_get_t(&a->scenes, box_atmos_scene_t, i);
        if (s->scene == scene) {
            result = s;
            break;
        }
    }

    return result;
}

/** Write the medium of a valid atmosphere as the LUT passes read it.
 *
 * @param medium The medium
 * @param out Receives the medium, every padding member zero
 */
static void box_atmos_desc(
    const AtmosphereMedium *medium,
    box_render_atmosphere_desc_t *out)
{
    box_atmos_medium_t m;
    int32_t c;
    box_atmos_medium(medium, &m);
    ecs_os_memset_t(out, 0, box_render_atmosphere_desc_t);
    out->radii[0] = m.bottom;
    out->radii[1] = m.top;
    out->radii[2] = m.rayleigh_height;
    out->radii[3] = m.mie_height;
    out->ground_albedo[0] = box_srgb8_to_linear(medium->ground_albedo.r);
    out->ground_albedo[1] = box_srgb8_to_linear(medium->ground_albedo.g);
    out->ground_albedo[2] = box_srgb8_to_linear(medium->ground_albedo.b);
    for (c = 0; c < 3; c ++) {
        out->rayleigh[c] = m.rayleigh_scattering[c];
        out->mie_scattering[c] = m.mie_scattering[c];
        out->mie_extinction[c] = m.mie_extinction[c];
        out->ozone[c] = m.ozone_absorption[c];
    }
}

/** Test whether two colors are equal.
 *
 * @param a The first color
 * @param b The second color
 * @return Whether every channel is equal
 */
static bool box_atmos_rgb_equal(
    rgb a,
    rgb b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

/** Test whether LUTs must be built: the backend lacks them, or a member of the medium they read
 * changed since their last build. The Mie anisotropy is not one, the views read it.
 *
 * @param l The LUTs
 * @param m The medium of their component in this frame
 * @return Whether they must be built
 */
static bool box_atmos_luts_stale(
    const box_atmos_luts_t *l,
    const AtmosphereMedium *m)
{
    const AtmosphereMedium *was = &l->medium;

    return !l->sent ||
        was->planet_radius != m->planet_radius ||
        was->thickness != m->thickness ||
        was->rayleigh.scale_height != m->rayleigh.scale_height ||
        was->rayleigh.scattering_scale != m->rayleigh.scattering_scale ||
        was->mie.scale_height != m->mie.scale_height ||
        was->mie.scattering_scale != m->mie.scattering_scale ||
        !box_atmos_rgb_equal(was->mie.tint, m->mie.tint) ||
        was->ozone_scale != m->ozone_scale ||
        !box_atmos_rgb_equal(was->ground_albedo, m->ground_albedo);
}

/** Build LUTs: create them on the backend or build them again, and count the build in the
 * lut_version.
 *
 * @param p The packet
 * @param l The LUTs
 * @param medium The medium to build them from
 * @param version The lut_version of their component
 */
static void box_atmos_luts_build(
    box_render_packet_t *p,
    box_atmos_luts_t *l,
    const AtmosphereMedium *medium,
    int32_t version)
{
    box_render_atmosphere_desc_t *desc = box_render_packet_resource(p, BOX_RENDER_ATMOSPHERE,
        l->sent ? BOX_RENDER_UPDATE : BOX_RENDER_CREATE, l->handle,
        sizeof(box_render_atmosphere_desc_t));
    box_atmos_desc(medium, &l->key);
    if (desc) {
        *desc = l->key;
    }

    l->medium = *medium;
    l->sent = true;
    l->version = version + 1;
}

/** Destroy LUTs on the backend and release their handle.
 *
 * @param a The state
 * @param p The packet, receives the destroy
 * @param l The LUTs
 */
static void box_atmos_luts_release(
    box_render_atmos_t *a,
    box_render_packet_t *p,
    const box_atmos_luts_t *l)
{
    if (l->sent) {
        box_render_packet_resource(p, BOX_RENDER_ATMOSPHERE, BOX_RENDER_DESTROY, l->handle, 0);
    }

    box_render_handles_release(&a->handles, l->handle);
}

/** Add the LUTs of a scene that got a valid atmosphere.
 *
 * @param a The state
 * @param scene The scene root
 * @return The LUTs, not sent
 */
static box_atmos_scene_t* box_atmos_add(
    box_render_atmos_t *a,
    ecs_entity_t scene)
{
    box_atmos_scene_t *result = ecs_vec_append_t(NULL, &a->scenes, box_atmos_scene_t);
    ecs_os_memset_t(result, 0, box_atmos_scene_t);
    result->scene = scene;
    result->luts.handle = box_render_handles_take(&a->handles);

    return result;
}

/** Visit the valid atmosphere of every scene and place, the first one of a scene that has several
 * as the light extract picks it, and build its LUTs when the backend lacks them or its medium
 * changed.
 *
 * @param world The world
 * @param a The state
 * @param p The packet
 */
static void box_atmos_collect(
    ecs_world_t *world,
    box_render_atmos_t *a,
    box_render_packet_t *p)
{
    ecs_iter_t it = ecs_query_iter(world, a->atmospheres);
    while (ecs_query_next(&it)) {
        const Atmosphere *values = ecs_field(&it, Atmosphere, 0);
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t scene = box_sector_place(world, it.entities[i],
                box_view_scene_field(&it, 1, i));
            box_atmos_scene_t *s = box_atmos_find(a, scene);
            if ((s && s->luts.seen) || box_atmos_error(&values[i])) {
                continue;
            }

            if (!s) {
                s = box_atmos_add(a, scene);
            }

            s->luts.seen = true;
            s->value = values[i];
            if (s->entity != it.entities[i] || box_atmos_luts_stale(&s->luts, &values[i].medium)) {
                const AtmosphereStatus *status = ecs_get(world, it.entities[i], AtmosphereStatus);
                s->entity = it.entities[i];
                box_atmos_luts_build(p, &s->luts, &values[i].medium,
                    status ? status->lut_version : s->luts.version);
            }
        }
    }
}

/** Add a CloudLayer to the layers of its scene, which keep the BOX_CLOUD_LAYER_MAX lowest entity
 * ids; warn once when a scene has more.
 *
 * @param a The state
 * @param s The LUTs of the scene
 * @param entity Entity with the CloudLayer
 * @param value Its values
 */
static void box_atmos_cloud_add(
    box_render_atmos_t *a,
    box_atmos_scene_t *s,
    ecs_entity_t entity,
    const CloudLayer *value)
{
    box_atmos_cloud_t *slot = NULL;
    int32_t i;
    if (s->cloud_count < BOX_CLOUD_LAYER_MAX) {
        slot = &s->clouds[s->cloud_count ++];
    } else {
        if (!a->clouds_warned) {
            ecs_warn("box.atmosphere: a scene has more than %d CloudLayers, the others are "
                "ignored", BOX_CLOUD_LAYER_MAX);
            a->clouds_warned = true;
        }

        for (i = 0; i < s->cloud_count; i ++) {
            if (s->clouds[i].entity > entity &&
                (!slot || s->clouds[i].entity > slot->entity))
            {
                slot = &s->clouds[i];
            }
        }
    }

    if (slot) {
        slot->entity = entity;
        slot->value = *value;
    }
}

/** Order two cloud layers by ascending altitude, then entity id.
 *
 * @param p1 The first layer
 * @param p2 The second layer
 * @return Their order
 */
static int box_atmos_cloud_compare(
    const void *p1,
    const void *p2)
{
    const box_atmos_cloud_t *c1 = p1, *c2 = p2;
    int result = (c1->value.altitude > c2->value.altitude) -
        (c1->value.altitude < c2->value.altitude);
    if (!result) {
        result = (c1->entity > c2->entity) - (c1->entity < c2->entity);
    }

    return result;
}

/** Collect the CloudLayers of every scene and place with LUTs, sort them by altitude and compute
 * the offsets of their wind at the total time.
 *
 * @param world The world
 * @param a The state
 * @param time Seconds the world advanced in total, the time of the packet
 */
static void box_atmos_collect_clouds(
    ecs_world_t *world,
    box_render_atmos_t *a,
    double time)
{
    int32_t i, j;
    for (i = 0; i < ecs_vec_count(&a->scenes); i ++) {
        ecs_vec_get_t(&a->scenes, box_atmos_scene_t, i)->cloud_count = 0;
    }

    ecs_iter_t it = ecs_query_iter(world, a->clouds);
    while (ecs_query_next(&it)) {
        const CloudLayer *values = ecs_field(&it, CloudLayer, 0);
        for (i = 0; i < it.count; i ++) {
            box_atmos_scene_t *s = box_atmos_find(a, box_sector_place(world, it.entities[i],
                box_view_scene_field(&it, 1, i)));
            if (s && s->luts.seen) {
                box_atmos_cloud_add(a, s, it.entities[i], &values[i]);
            }
        }
    }

    for (i = 0; i < ecs_vec_count(&a->scenes); i ++) {
        box_atmos_scene_t *s = ecs_vec_get_t(&a->scenes, box_atmos_scene_t, i);
        qsort(s->clouds, (size_t)s->cloud_count, sizeof(box_atmos_cloud_t),
            box_atmos_cloud_compare);
        for (j = 0; j < s->cloud_count; j ++) {
            box_atmos_cloud_t *c = &s->clouds[j];
            LightCookie wind = {
                .size = c->value.size,
                .offset = { c->value.offset[0], c->value.offset[1] },
                .velocity = { c->value.velocity[0], c->value.velocity[1] }
            };
            box_render_cookie_offset(&wind, time, c->offset);
            box_render_cookie_drift(&wind, time, c->drift);
        }
    }
}

/** Hand the LUTs of the planets that lose their record to the next extract, which destroys them
 * and releases their handles.
 *
 * @param it The iterator of the hook
 */
static void box_atmos_planet_on_remove(
    ecs_iter_t *it)
{
    box_render_atmos_t *a = box_atmos_state(it->world);
    const RenderPlanetAtmosphere *r = ecs_field(it, RenderPlanetAtmosphere, 0);
    int32_t i;
    for (i = 0; a && !ecs_is_fini(it->world) && i < it->count; i ++) {
        if (r[i].luts.handle) {
            box_atmos_released_t *out = ecs_vec_append_t(NULL, &a->released,
                box_atmos_released_t);
            out->handle = r[i].luts.handle;
            out->generation = r[i].luts.sent ? r[i].generation : 0;
        }
    }
}

/** Give the copy of a planet record no LUTs, as the LUTs and their handle belong to the entity
 * it was copied from.
 *
 * @param dst_ptr The destination values
 * @param src_ptr The source values
 * @param count Number of values
 * @param ti Type info
 */
static void box_atmos_planet_copy(
    void *dst_ptr,
    const void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)src_ptr;
    (void)ti;
    ecs_os_memset(dst_ptr, 0, count * ECS_SIZEOF(RenderPlanetAtmosphere));
}

/** Destroy the LUTs of the removed planets the backend has and release their handles.
 *
 * @param a The state
 * @param p The packet
 */
static void box_atmos_planets_release_removed(
    box_render_atmos_t *a,
    box_render_packet_t *p)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&a->released); i ++) {
        const box_atmos_released_t *r = ecs_vec_get_t(&a->released, box_atmos_released_t, i);
        if (r->generation && r->generation == p->generation) {
            box_render_packet_resource(p, BOX_RENDER_ATMOSPHERE, BOX_RENDER_DESTROY,
                r->handle, 0);
        }

        box_render_handles_release(&a->handles, r->handle);
    }

    ecs_vec_clear(&a->released);
}

/** Get the record of a planet as of the packet being built, adding it when the entity got
 * PlanetAtmosphere before the module; such a record lands at the end of the extract.
 *
 * @param stage The stage of the extract
 * @param p The packet
 * @param e The entity
 * @param r The record of the entity, NULL for none
 * @return The record, NULL until it lands
 */
static RenderPlanetAtmosphere* box_atmos_planet_current(
    ecs_world_t *stage,
    const box_render_packet_t *p,
    ecs_entity_t e,
    RenderPlanetAtmosphere *r)
{
    if (!r) {
        ecs_add(stage, e, RenderPlanetAtmosphere);
    } else if (r->generation != p->generation) {
        r->generation = p->generation;
        r->luts.sent = false;
    }

    return r;
}

/** Visit every PlanetAtmosphere, build the LUTs of a valid one when the backend lacks them or
 * its medium changed, release those of an invalid one, and write the lut_version and the error
 * into its status when they changed.
 *
 * @param world The world
 * @param stage The stage of the extract
 * @param a The state
 * @param p The packet
 */
static void box_atmos_collect_planets(
    ecs_world_t *world,
    ecs_world_t *stage,
    box_render_atmos_t *a,
    box_render_packet_t *p)
{
    ecs_iter_t it = ecs_query_iter(world, a->planets);
    while (ecs_query_next(&it)) {
        const PlanetAtmosphere *values = ecs_field(&it, PlanetAtmosphere, 0);
        const WorldTransform *transforms = ecs_field(&it, WorldTransform, 1);
        const PlanetAtmosphereStatus *statuses = ecs_field(&it, PlanetAtmosphereStatus, 3);
        RenderPlanetAtmosphere *records = ecs_field(&it, RenderPlanetAtmosphere, 4);
        bool spread = box_transform_spread(world, it.table);
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            const PlanetAtmosphereStatus *status = statuses ? &statuses[i] : NULL;
            const char *error = box_atmos_planet_error(&values[i]);
            int32_t version = status ? status->lut_version : 0;
            RenderPlanetAtmosphere *r = box_atmos_planet_current(stage, p, e,
                records ? &records[i] : NULL);
            if (r && error && r->luts.handle) {
                box_atmos_luts_release(a, p, &r->luts);
                ecs_os_memset_t(&r->luts, 0, box_atmos_luts_t);
            }

            if (r && !error) {
                if (!r->luts.handle) {
                    r->luts.handle = box_render_handles_take(&a->handles);
                    r->luts.version = version;
                }

                box_atmos_planet_t *l = ecs_vec_append_t(NULL, &a->planet_luts,
                    box_atmos_planet_t);
                ecs_os_memset_t(l, 0, box_atmos_planet_t);
                l->entity = e;
                l->scene = box_view_scene_field(&it, 2, i);
                l->place = box_sector_place(world, e, l->scene);
                l->value = values[i];
                WorldTransform buf;
                const WorldTransform *t = spread
                    ? box_transform_spread_world(world, it.entities[i], &buf)
                    : transforms ? &transforms[i] : NULL;
                if (t) {
                    box_dvec3_rel(t->position, p->origin, l->center);
                    l->scale = box_transform_world_scale(t);
                } else {
                    glm_vec3_zero(l->center);
                    l->scale = 1.0f;
                }

                if (box_atmos_luts_stale(&r->luts, &values[i].medium)) {
                    box_atmos_luts_build(p, &r->luts, &values[i].medium, version);
                }

                l->luts = r->luts;
                version = r->luts.version;
            }

            bool same_error = !status || (error
                ? status->error && !strcmp(status->error, error)
                : !status->error);
            if (status && (!same_error || status->lut_version != version)) {
                PlanetAtmosphereStatus value = {
                    .lut_version = version,
                    .error = ECS_CONST_CAST(char*, error)
                };
                ecs_set_ptr(world, e, PlanetAtmosphereStatus, &value);
            }
        }
    }
}

/** Keep the LUTs of the scenes with a valid Atmosphere and of the valid PlanetAtmospheres, and
 * destroy the others.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractAtmosphere(
    ecs_iter_t *it)
{
    box_render_atmos_t *a = it->ctx;
    ecs_world_t *world = it->world;
    box_render_packet_t *p = NULL;
    int32_t i;
    if (!a->atmospheres && !ecs_vec_count(&a->scenes) && !ecs_vec_count(&a->planet_luts)) {
        goto done;
    }

    p = box_render_packet(world);
    if (p->generation != a->generation) {
        for (i = 0; i < ecs_vec_count(&a->scenes); i ++) {
            ecs_vec_get_t(&a->scenes, box_atmos_scene_t, i)->luts.sent = false;
        }

        a->generation = p->generation;
    }

    for (i = 0; i < ecs_vec_count(&a->scenes); i ++) {
        ecs_vec_get_t(&a->scenes, box_atmos_scene_t, i)->luts.seen = false;
    }

    if (a->atmospheres) {
        box_atmos_collect(world, a, p);
    }

    for (i = ecs_vec_count(&a->scenes) - 1; i >= 0; i --) {
        box_atmos_scene_t *s = ecs_vec_get_t(&a->scenes, box_atmos_scene_t, i);
        if (!s->luts.seen) {
            box_atmos_luts_release(a, p, &s->luts);
            ecs_vec_remove_t(&a->scenes, box_atmos_scene_t, i);
        }
    }

    if (a->clouds) {
        box_atmos_collect_clouds(world, a, p->effect_time);
    }

    ecs_vec_clear(&a->planet_luts);
    box_atmos_planets_release_removed(a, p);
    if (a->planets) {
        box_atmos_collect_planets(world, it->stage, a, p);
    }

done:
    return;
}

/** Write the main light of the atmosphere of a scene, which the in scatter color of a fog
 * whose HeightFog.atmosphere is the atmosphere of the scene follows.
 *
 * @param lights The state of the light extract
 * @param scene The scene
 * @param out The atmosphere inputs of a view, zeroed
 */
static void box_atmos_view_fog(
    const void *lights,
    ecs_entity_t scene,
    box_render_view_atmos_t *out)
{
    float color[3], fade = 0;
    bool moon = false;
    if (box_render_lights_atmos_main(lights, scene, out->fog_light, color, &fade, &moon)) {
        out->fog_light[3] = fade;
        if (moon) {
            glm_vec3_scale(color, 1.0f / GLM_PIf, out->fog_moon);
            out->fog_moon[3] = 1.0f;
        }
    }
}

/** Write the cloud layers of a scene seen from a point: those with a size above 0 and a texture
 * the backend has an image of, in the order of the scene.
 *
 * @param world The world
 * @param s The LUTs of the scene
 * @param x Absolute world X of the point
 * @param y Absolute world Y of the point
 * @param z Absolute world Z of the point
 * @param out Receives the layers, BOX_CLOUD_LAYER_MAX at most
 * @return The layers written
 */
static int32_t box_atmos_clouds_from(
    const ecs_world_t *world,
    const box_atmos_scene_t *s,
    double x,
    double y,
    double z,
    box_render_cloud_layer_t *out)
{
    const box_textures_t *textures = box_textures_get(world);
    int32_t i, result = 0;
    for (i = 0; i < s->cloud_count && result < BOX_CLOUD_LAYER_MAX; i ++) {
        const box_atmos_cloud_t *c = &s->clouds[i];
        const CloudLayer *value = &c->value;
        uint32_t handle = value->texture && value->size > 0
            ? box_textures_handle(textures, value->texture)
            : 0;
        if (!handle) {
            continue;
        }

        box_render_cloud_layer_t *l = &out[result ++];
        double size = value->size;
        l->texture = handle;
        l->inv_size = 1.0f / value->size;
        l->height = (float)((double)value->altitude - y);
        l->altitude = value->altitude;
        l->offset[0] = c->offset[0];
        l->offset[1] = c->offset[1];
        l->origin[0] = box_wrapf((x + (double)c->offset[0]) / size, 1.0);
        l->origin[1] = box_wrapf((z + (double)c->offset[1]) / size, 1.0);
        l->tile[0] = box_render_cloud_tile((x + c->drift[0]) / size, l->origin[0]);
        l->tile[1] = box_render_cloud_tile((z + c->drift[1]) / size, l->origin[1]);
        l->threshold = value->threshold;
        l->softness = glm_max(value->softness, 0.0f);
        l->density = glm_max(value->density, 0.0f);
        l->tint[0] = box_srgb8_to_linear(value->tint.r);
        l->tint[1] = box_srgb8_to_linear(value->tint.g);
        l->tint[2] = box_srgb8_to_linear(value->tint.b);
        l->entity = c->entity;
    }

    return result;
}

/** Write the cloud layers of a view that draws the sky, seen from its camera.
 *
 * @param world The world
 * @param s The LUTs of the scene of the view
 * @param origin Render origin of the frame
 * @param v The view
 */
static void box_atmos_view_clouds(
    const ecs_world_t *world,
    const box_atmos_scene_t *s,
    const double *origin,
    box_render_view_t *v)
{
    box_render_view_atmos_t *out = &v->atmos;
    out->cloud_count = box_atmos_clouds_from(world, s,
        origin[0] + (double)v->camera_transform[3][0],
        origin[1] + (double)v->camera_transform[3][1],
        origin[2] + (double)v->camera_transform[3][2], out->clouds);
}

/** Write the inputs of the sky view and aerial perspective of a view of a scene with LUTs.
 *
 * @param world The world
 * @param lights The state of the light extract
 * @param s The LUTs of the scene of the view
 * @param p The packet, records that it runs the atmosphere shader
 * @param v The view
 */
static void box_atmos_view(
    const ecs_world_t *world,
    const void *lights,
    const box_atmos_scene_t *s,
    box_render_packet_t *p,
    box_render_view_t *v)
{
    const double *origin = p->origin;
    const Atmosphere *value = &s->value;
    box_render_view_atmos_t *out = &v->atmos;
    float camera_y = (float)(origin[1] + (double)v->camera_transform[3][1]);
    float scale = value->night_intensity;
    ecs_os_memset_t(out, 0, box_render_view_atmos_t);
    v->atmosphere = s->luts.handle;
    box_render_packet_use(p, BOX_RENDER_SHADER_ATMOSPHERE);
    if (!box_render_lights_atmos_sun(lights, s->scene, out->sun, out->sun_color)) {
        glm_vec3_copy((vec3){0, -1, 0}, out->sun);
        glm_vec3_zero(out->sun_color);
    }

    out->night[0] = box_srgb8_to_linear(value->night_tint.r) * scale;
    out->night[1] = box_srgb8_to_linear(value->night_tint.g) * scale;
    out->night[2] = box_srgb8_to_linear(value->night_tint.b) * scale;
    float radius = glm_rad(glm_min(value->sun_radius, 90.0f));
    out->sun_disk[0] = cosf(radius);
    out->sun_disk[1] = sinf(radius);
    out->sun_disk[2] = glm_max(value->sun_disk_intensity, 0.0f);
    if (!box_render_lights_atmos_moon(lights, s->scene, out->moon, out->moon_color,
        &out->moon[3]))
    {
        glm_vec4_copy((vec4){0, -1, 0, 0}, out->moon);
        glm_vec3_zero(out->moon_color);
    }

    radius = glm_rad(glm_min(value->moon_radius, 90.0f));
    out->moon_disk[0] = cosf(radius);
    out->moon_disk[1] = sinf(radius);
    out->moon_disk[2] = glm_max(value->moon_disk_intensity, 0.0f) *
        glm_max(value->moon_albedo, 0.0f);
    out->moon_disk[3] = glm_max(value->earthshine, 0.0f);
    out->altitude = glm_max(value->ground_altitude +
        (camera_y - value->sea_level) / value->units_per_km, (float)BOX_ATMOS_PLANET_OFFSET);
    out->mie_anisotropy = value->medium.mie.anisotropy;
    out->aerial_distance = value->aerial_distance;
    out->aerial_intensity = value->aerial_intensity;
    out->km_per_unit = 1.0f / value->units_per_km;
    box_atmos_view_fog(lights, s->scene, out);
    out->sky = v->view ? v->light_settings.atmosphere : true;
    out->entity = s->entity;
    if (out->sky) {
        box_atmos_view_clouds(world, s, origin, v);
    }
}

/** Order planet shells by their distance from the camera, farthest first, then by index.
 *
 * @param p1 The first planet
 * @param p2 The second planet
 * @return Negative when the first is farther
 */
static int box_atmos_planet_compare(
    const void *p1,
    const void *p2)
{
    const box_atmos_planet_order_t *o1 = p1, *o2 = p2;
    int result = (o1->distance < o2->distance) - (o1->distance > o2->distance);
    if (!result) {
        result = (o1->index > o2->index) - (o1->index < o2->index);
    }

    return result;
}

/** Get the km in a world unit of a planet: its planet_radius over its radius in world units,
 * the radius times the uniform world scale of the entity.
 *
 * @param l The LUTs of the planet
 * @return The km per world unit, 0 for a planet flattened to a scale of 0
 */
static float box_atmos_planet_km(
    const box_atmos_planet_t *l)
{
    float radius = l->value.radius * l->scale;

    return radius > 0.0f ? l->value.medium.planet_radius / radius : 0.0f;
}

/** Get the sun of a planet: its PlanetAtmosphere.sun, or the first one, of its place, else of its
 * scene.
 *
 * @param lights The state of the light extract
 * @param l The LUTs of the planet
 * @param direction Receives the normalized direction toward the sun
 * @param color Receives its linear color times intensity
 * @return Whether the planet has a sun
 */
static bool box_atmos_planet_sun(
    const void *lights,
    const box_atmos_planet_t *l,
    float *direction,
    float *color)
{
    return box_render_lights_planet_sun(lights, l->place, l->value.sun, direction, color) ||
        box_render_lights_planet_sun(lights, l->scene, l->value.sun, direction, color);
}

/** Write the shell of a planet as a view draws it, lit by its sun.
 *
 * @param lights The state of the light extract
 * @param l The LUTs of the planet
 * @param out Receives the shell
 */
static void box_atmos_planet_record(
    const void *lights,
    const box_atmos_planet_t *l,
    box_render_planet_atmos_t *out)
{
    const PlanetAtmosphere *value = &l->value;
    ecs_os_memset_t(out, 0, box_render_planet_atmos_t);
    out->medium = l->luts.key;
    glm_vec3_copy(ECS_CONST_CAST(float*, l->center), out->center);
    out->center[3] = box_atmos_planet_km(l);
    if (!box_atmos_planet_sun(lights, l, out->sun, out->sun_color)) {
        glm_vec3_copy((vec3){0, -1, 0}, out->sun);
        glm_vec3_zero(out->sun_color);
    }

    out->sun[3] = value->medium.mie.anisotropy;
    out->sun_color[3] = glm_max(value->intensity, 0.0f);
    out->atmosphere = l->luts.handle;
    out->entity = l->entity;
}

/** Give a view the shells of the planets of its scene that may be in its frustum, back to front:
 * a lit view of a View entity with a depth that sees the outdoors.

 *
 * @param lights The state of the light extract
 * @param a The state
 * @param p The packet
 * @param v The view
 */
static void box_atmos_view_planets(
    const void *lights,
    box_render_atmos_t *a,
    box_render_packet_t *p,
    box_render_view_t *v)
{
    int32_t i, count;
    v->planet_first = ecs_vec_count(&p->planet_atmospheres);
    v->planet_count = 0;
    if (!v->view || !v->light_settings.enabled || !box_camera_has_depth(&v->camera_data) ||
        !box_render_portal_outdoors(v))
    {
        goto done;
    }


    ecs_vec_clear(&a->planet_order);
    for (i = 0; i < ecs_vec_count(&a->planet_luts); i ++) {
        const box_atmos_planet_t *l = ecs_vec_get_t(&a->planet_luts, box_atmos_planet_t, i);
        const AtmosphereMedium *m = &l->value.medium;
        float top = (m->planet_radius + m->thickness) * l->value.radius * l->scale /
            m->planet_radius;
        if (!(top > 0.0f) || l->scene != v->scene ||
            !box_render_view_sees(v, l->center, top))
        {
            continue;
        }

        box_atmos_planet_order_t *o = ecs_vec_append_t(
            NULL, &a->planet_order, box_atmos_planet_order_t);
        o->distance = glm_vec3_distance(v->camera_transform[3],
            ECS_CONST_CAST(float*, l->center));
        o->index = i;
    }

    count = ecs_vec_count(&a->planet_order);
    box_atmos_planet_order_t *order = ecs_vec_first_t(
        &a->planet_order, box_atmos_planet_order_t);
    if (count > 1) {
        qsort(order, (size_t)count, sizeof(box_atmos_planet_order_t),
            box_atmos_planet_compare);
    }

    for (i = 0; i < count; i ++) {
        box_render_packet_use(p, BOX_RENDER_SHADER_ATMOSPHERE);
        box_render_packet_use(p, BOX_RENDER_SHADER_PLANET_ATMOSPHERE);
        box_atmos_planet_record(lights, ecs_vec_get_t(&a->planet_luts, box_atmos_planet_t,
            order[i].index), ecs_vec_append_t(NULL, &p->planet_atmospheres,
                box_render_planet_atmos_t));
    }

    v->planet_count = count;
done:
    return;
}

/** Write the planet light of every valid PlanetAtmosphere whose meshes took a planet light
 * slot: its center, radii, the direction toward its sun and the angular radius of its disk.
 *
 * @param world The world
 * @param lights The state of the light extract
 * @param a The state
 * @param p The packet
 */
static void box_atmos_planet_lights(
    const ecs_world_t *world,
    const void *lights,
    const box_render_atmos_t *a,
    box_render_packet_t *p)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&a->planet_luts); i ++) {
        const box_atmos_planet_t *l = ecs_vec_get_t(&a->planet_luts, box_atmos_planet_t, i);
        uint32_t slot = box_render_planet_light_slot(world, l->entity);
        float color[4];
        if (!slot) {
            continue;
        }

        box_render_planet_light_t *out = ecs_vec_append_t(
            NULL, &p->planet_lights, box_render_planet_light_t);
        ecs_os_memset_t(out, 0, box_render_planet_light_t);
        box_render_packet_use(p, BOX_RENDER_SHADER_ATMOSPHERE);
        glm_vec3_copy(ECS_CONST_CAST(float*, l->center), out->center);
        out->center[3] = box_atmos_planet_km(l);
        out->radii[0] = l->luts.key.radii[0];
        out->radii[1] = l->luts.key.radii[1];
        out->radii[3] = glm_max(l->value.intensity, 0.0f);
        if (box_atmos_planet_sun(lights, l, out->sun, color) &&
            glm_vec3_norm(out->sun) > 0.0f)
        {
            glm_vec3_normalize(out->sun);
        } else {
            glm_vec3_copy((vec3){0, -1, 0}, out->sun);
        }

        out->sun[3] = glm_rad(glm_clamp(l->value.sun_radius, 0.0f, 90.0f));
        out->slot = slot;
        out->atmosphere = l->luts.handle;
        out->entity = l->entity;
    }
}

/** Give every view of a place or scene with LUTs its atmosphere and every lit view the planet
 * shells of its scene, after the light extract found the suns.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractAtmosphereViews(
    ecs_iter_t *it)
{
    box_render_atmos_t *a = box_atmos_state(it->world);
    const void *lights = box_render_lights_state(it->world);
    box_render_packet_t *p = NULL;
    int32_t i, count;
    if (!a || (!ecs_vec_count(&a->scenes) && !ecs_vec_count(&a->planet_luts))) {
        goto done;
    }

    p = box_render_packet(it->world);
    box_atmos_planet_lights(it->world, lights, a, p);
    count = ecs_vec_count(&p->views);
    for (i = 0; i < count; i ++) {
        box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
        const box_atmos_scene_t *s = box_atmos_find(a, v->place);
        if (!s) {
            s = box_atmos_find(a, v->scene);
        }

        if (s && s->luts.seen) {
            box_atmos_view(it->world, lights, s, p, v);
        }

        box_atmos_view_planets(lights, a, p, v);
    }

done:
    return;
}

/** Write the inputs of the environment of a scene with LUTs: its sky seen from the ground, the
 * ground altitude at world X and Z 0, and its cloud layers seen from there.
 *
 * @param world The world
 * @param lights The state of the light extract
 * @param s The LUTs of the scene
 * @param out Receives the inputs, version 0
 */
static void box_atmos_env_inputs(
    const ecs_world_t *world,
    const void *lights,
    const box_atmos_scene_t *s,
    box_render_atmosphere_env_t *out)
{
    const Atmosphere *value = &s->value;
    float scale = value->night_intensity;
    ecs_os_memset_t(out, 0, box_render_atmosphere_env_t);
    out->atmosphere = s->luts.handle;
    out->altitude = glm_max(value->ground_altitude, (float)BOX_ATMOS_PLANET_OFFSET);
    out->mie_anisotropy = value->medium.mie.anisotropy;
    if (!box_render_lights_atmos_sun(lights, s->scene, out->sun, out->sun_color)) {
        glm_vec3_copy((vec3){0, -1, 0}, out->sun);
    }

    if (!box_render_lights_atmos_moon(lights, s->scene, out->moon, out->moon_color,
        &out->moon[3]))
    {
        glm_vec3_copy((vec3){0, -1, 0}, out->moon);
    }

    out->night[0] = box_srgb8_to_linear(value->night_tint.r) * scale;
    out->night[1] = box_srgb8_to_linear(value->night_tint.g) * scale;
    out->night[2] = box_srgb8_to_linear(value->night_tint.b) * scale;
    out->aerial_intensity = value->aerial_intensity;
    out->km_per_unit = 1.0f / value->units_per_km;
    out->cloud_count = box_atmos_clouds_from(world, s, 0.0, value->sea_level, 0.0,
        out->clouds);
}

/** Check whether a light of an environment changed enough since its last render to show: its
 * direction turned by more than an angle, or a channel of its color changed by more than
 * BOX_RENDER_ATMOS_ENV_COLOR of the brightest channel it had.
 *
 * @param was_dir Direction at the last render
 * @param was_color Color at the last render
 * @param dir Direction now
 * @param color Color now
 * @param cos_angle Cosine of the angle
 * @return Whether the environment is rendered again
 */
static bool box_atmos_env_light_changed(
    const float *was_dir,
    const float *was_color,
    const float *dir,
    const float *color,
    float cos_angle)
{
    float ref = glm_max(glm_max(was_color[0], was_color[1]), was_color[2]);
    bool result = glm_vec3_dot(ECS_CONST_CAST(float*, was_dir), ECS_CONST_CAST(float*, dir)) <
        cos_angle;
    int32_t c;
    for (c = 0; c < 3 && !result; c ++) {
        result = fabsf(color[c] - was_color[c]) > BOX_RENDER_ATMOS_ENV_COLOR * ref;
    }

    return result;
}

/** How the inputs of the environment of a scene changed since its last render */
typedef enum box_atmos_env_change_t {
    BOX_ATMOS_ENV_SAME,     /**< Not enough to show, the environment is not rendered */
    BOX_ATMOS_ENV_MOVED,    /**< Only cloud layers moved, rendered without new captures */
    BOX_ATMOS_ENV_CHANGED   /**< Rendered, and the captures that fill with it capture again */
} box_atmos_env_change_t;

/** Check how the cloud layers of an environment changed since its last render: a layer was
 * added, removed or changed, or one only moved more than BOX_RENDER_CLOUD_ENV_MOVE of its size.
 *
 * @param was The inputs of the last render
 * @param in The inputs of this frame
 * @return The change
 */
static box_atmos_env_change_t box_atmos_env_clouds_changed(
    const box_render_atmosphere_env_t *was,
    const box_render_atmosphere_env_t *in)
{
    box_atmos_env_change_t result = BOX_ATMOS_ENV_SAME;
    int32_t i;
    if (was->cloud_count != in->cloud_count || was->km_per_unit != in->km_per_unit ||
        was->aerial_intensity != in->aerial_intensity)
    {
        result = in->cloud_count || was->cloud_count
            ? BOX_ATMOS_ENV_CHANGED
            : BOX_ATMOS_ENV_SAME;
        goto done;
    }

    for (i = 0; i < in->cloud_count; i ++) {
        const box_render_cloud_layer_t *w = &was->clouds[i], *l = &in->clouds[i];
        if (w->entity != l->entity || w->texture != l->texture ||
            w->inv_size != l->inv_size || w->height != l->height ||
            w->threshold != l->threshold || w->softness != l->softness ||
            w->density != l->density || ecs_os_memcmp(w->tint, l->tint, ECS_SIZEOF(w->tint)))
        {
            result = BOX_ATMOS_ENV_CHANGED;
            break;
        }

        if (box_render_cloud_moved(w->offset, l->offset, 1.0f / l->inv_size)) {
            result = BOX_ATMOS_ENV_MOVED;
        }
    }

done:
    return result;
}

/** Check whether the environment of a scene is rendered again with new inputs: it never was,
 * its cubemap is new or empty, the medium changed, the sun or moon changed enough to show, or
 * its cloud layers changed or moved enough to show.
 *
 * @param world The world
 * @param s The LUTs of the scene
 * @param handle Handle of the cubemap
 * @param in The inputs of this frame
 * @return The change
 */
static box_atmos_env_change_t box_atmos_env_changed(
    const ecs_world_t *world,
    const box_atmos_scene_t *s,
    uint32_t handle,
    const box_render_atmosphere_env_t *in)
{
    const box_render_atmosphere_env_t *was = &s->env;
    float angle = glm_clamp(s->value.ibl_update_angle, 0.0f, 180.0f);
    float cos_angle = cosf(glm_rad(angle));
    bool changed = !s->env_sent || s->env_entity != s->entity || s->env_handle != handle ||
        !box_render_environment_content(world, s->entity);
    box_atmos_env_change_t result = BOX_ATMOS_ENV_SAME;
    if (!changed) {
        changed = ecs_os_memcmp_t(&s->env_key, &s->luts.key, box_render_atmosphere_desc_t) ||
            was->atmosphere != in->atmosphere || was->altitude != in->altitude ||
            was->mie_anisotropy != in->mie_anisotropy ||
            ecs_os_memcmp(was->night, in->night, ECS_SIZEOF(float) * 4);
    }

    if (!changed) {
        changed = box_atmos_env_light_changed(was->sun, was->sun_color, in->sun, in->sun_color,
            cos_angle) ||
            box_atmos_env_light_changed(was->moon, was->moon_color, in->moon, in->moon_color,
                cos_angle);
    }

    result = changed ? BOX_ATMOS_ENV_CHANGED : box_atmos_env_clouds_changed(was, in);

    return result;
}

/** Render the sky of a scene with LUTs into the environment of the entity of its Atmosphere
 * when that changed enough since the last render.
 *
 * @param world The world
 * @param lights The state of the light extract
 * @param p The packet
 * @param s The LUTs of the scene
 */
static void box_atmos_environment(
    ecs_world_t *world,
    const void *lights,
    box_render_packet_t *p,
    box_atmos_scene_t *s)
{
    uint32_t handle = box_render_environment_handle(world, s->entity);
    box_render_atmosphere_env_t in;
    if (!handle) {
        s->env_sent = false;
        goto done;
    }

    box_atmos_env_inputs(world, lights, s, &in);
    box_atmos_env_change_t change = box_atmos_env_changed(world, s, handle, &in);
    if (change == BOX_ATMOS_ENV_SAME) {
        goto done;
    }

    in.version = change == BOX_ATMOS_ENV_MOVED
        ? box_render_environment_sent_moved(world, s->entity)
        : box_render_environment_sent(world, s->entity);
    box_render_atmosphere_env_t *desc = box_render_packet_resource(p,
        BOX_RENDER_ATMOSPHERE_ENVIRONMENT, BOX_RENDER_UPDATE, handle,
        sizeof(box_render_atmosphere_env_t));
    if (desc) {
        *desc = in;
    }

    s->env = in;
    s->env_key = s->luts.key;
    s->env_entity = s->entity;
    s->env_handle = handle;
    s->env_sent = true;
done:
    return;
}

/** Render the environment of every scene with LUTs whose sky changed enough to show.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractAtmosphereEnvironment(
    ecs_iter_t *it)
{
    box_render_atmos_t *a = box_atmos_state(it->world);
    const void *lights = box_render_lights_state(it->world);
    box_render_packet_t *p = NULL;
    int32_t i;
    if (!a || !ecs_vec_count(&a->scenes)) {
        goto done;
    }

    p = box_render_packet(it->world);
    for (i = 0; i < ecs_vec_count(&a->scenes); i ++) {
        box_atmos_scene_t *s = ecs_vec_get_t(&a->scenes, box_atmos_scene_t, i);
        if (s->luts.seen) {
            box_atmos_environment(it->world, lights, p, s);
        }
    }

done:
    return;
}

/** Free the state of the atmosphere extract.
 *
 * @param ctx The state
 */
static void box_atmos_free(
    void *ctx)
{
    box_render_atmos_t *a = ctx;
    ecs_vec_fini_t(NULL, &a->scenes, box_atmos_scene_t);
    ecs_vec_fini_t(NULL, &a->planet_luts, box_atmos_planet_t);
    ecs_vec_fini_t(NULL, &a->released, box_atmos_released_t);
    ecs_vec_fini_t(NULL, &a->planet_order, box_atmos_planet_order_t);
    box_render_handles_fini(&a->handles);
    ecs_os_free(a);
}

void box_render_atmosphere_init(
    ecs_world_t *world)
{
    box_render_atmos_t *a = ecs_os_calloc_t(box_render_atmos_t);
    ecs_vec_init_t(NULL, &a->scenes, box_atmos_scene_t, 0);
    ecs_vec_init_t(NULL, &a->planet_luts, box_atmos_planet_t, 0);
    ecs_vec_init_t(NULL, &a->released, box_atmos_released_t, 0);
    ecs_vec_init_t(NULL, &a->planet_order, box_atmos_planet_order_t, 0);
    box_render_handles_init(&a->handles, BOX_ATMOS_HANDLE_FIRST);

    ECS_COMPONENT_DEFINE(world, RenderAtmosphere);
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.Atmosphere" }),
        .phase = RenderExtract,
        .run = BoxRenderExtractAtmosphere,
        .ctx = a
    });
    box_state_hooks(world, RenderAtmosphere, box_atmos_free);
    ecs_singleton_set(world, RenderAtmosphere, { a });
}

void box_render_atmosphere_views_init(
    ecs_world_t *world)
{
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.AtmosphereViews" }),
        .phase = RenderExtract,
        .run = BoxRenderExtractAtmosphereViews
    });
}

void box_render_atmosphere_environment_init(
    ecs_world_t *world)
{
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.AtmosphereEnvironment" }),
        .phase = RenderExtract,
        .run = BoxRenderExtractAtmosphereEnvironment
    });
}

void box_render_atmosphere_import(
    ecs_world_t *world)
{
    box_render_atmos_t *a = box_atmos_state(world);
    if (a && !a->atmospheres) {
        a->atmospheres = ecs_query(world, {
            .entity = ecs_entity(world, { .name = "Atmospheres" }),
            .terms = {
                { .id = ecs_id(Atmosphere), .inout = EcsIn },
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

    if (a && !a->planets) {
        ECS_COMPONENT_DEFINE(world, RenderPlanetAtmosphere);
        ecs_set_hooks(world, RenderPlanetAtmosphere, {
            .ctor = flecs_default_ctor,
            .copy = box_atmos_planet_copy,
            .on_remove = box_atmos_planet_on_remove
        });
        ecs_add_pair(world, ecs_id(RenderPlanetAtmosphere), EcsOnInstantiate, EcsDontInherit);
        box_types_status(world, ecs_id(PlanetAtmosphere), ecs_id(RenderPlanetAtmosphere));
        a->planets = ecs_query(world, {
            .entity = ecs_entity(world, { .name = "PlanetAtmospheres" }),
            .terms = {
                { .id = ecs_id(PlanetAtmosphere), .inout = EcsIn },
                { .id = ecs_id(WorldTransform), .inout = EcsIn, .oper = EcsOptional },
                {
                    .id = ecs_id(Scene),
                    .src.id = EcsSelf | EcsUp,
                    .trav = EcsChildOf,
                    .inout = EcsInOutNone,
                    .oper = EcsOptional
                },
                { .id = ecs_id(PlanetAtmosphereStatus), .inout = EcsIn, .oper = EcsOptional },
                {
                    .id = ecs_id(RenderPlanetAtmosphere),
                    .inout = EcsInOut,
                    .oper = EcsOptional
                }
            },
            .cache_kind = EcsQueryCacheAuto
        });
        box_render_planet_observers(world);
    }

    if (a && !a->clouds) {
        a->clouds = ecs_query(world, {
            .entity = ecs_entity(world, { .name = "CloudLayers" }),
            .terms = {
                { .id = ecs_id(CloudLayer), .inout = EcsIn },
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
}

int32_t box_render_atmosphere_version(
    const ecs_world_t *world,
    ecs_entity_t scene,
    ecs_entity_t entity,
    int32_t current)
{
    const box_render_atmos_t *a = box_atmos_state(world);
    const box_atmos_scene_t *s = a ? box_atmos_find(a, scene) : NULL;

    return s && s->luts.sent && s->entity == entity ? s->luts.version : current;
}

uint32_t box_render_atmosphere_handle(
    const ecs_world_t *world,
    ecs_entity_t scene)
{
    const box_render_atmos_t *a = box_atmos_state(world);
    const box_atmos_scene_t *s = a ? box_atmos_find(a, scene) : NULL;

    return s ? s->luts.handle : 0;
}

bool box_render_cloud_moved(
    const float *was,
    const float *now,
    float size)
{
    float d[2];
    int32_t c;
    bool result = false;
    if (!(size > 0)) {
        goto done;
    }

    for (c = 0; c < 2; c ++) {
        d[c] = fmodf(fabsf(now[c] - was[c]), size);
        d[c] = glm_min(d[c], size - d[c]);
    }

    result = d[0] * d[0] + d[1] * d[1] > (size * BOX_RENDER_CLOUD_ENV_MOVE) *
        (size * BOX_RENDER_CLOUD_ENV_MOVE);
done:
    return result;
}

