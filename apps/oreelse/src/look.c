/**
 * @file look.c
 * @brief The look: the render quality tier of OreQuality applied to the surfaces and the world
 * view, the cloud shadows of the sun (OreCloudShadow), the script function
 * oreelse.cycleQuality() the pause screen's button calls, and the script function oreelse.srgb()
 * of the colors computed in script.
 *
 * The settings of every tier are the OreQualityTiers singleton (etc/config.flecs). The tier starts High at every
 * start of the app (oreelse.flecs) and a restart keeps it.
 *
 * The world colors of the port are the sRGB encoding of the original's linear ones (README.md,
 * Colors); a world color computed in script (the tints of the flora) computes the original's
 * bytes and encodes them with srgb(). The UI keeps the original's bytes.
 */

#include "game.h"
#include <math.h>

/** Set a float when it differs.
 *
 * @param value The value
 * @param next The value to set
 * @return Whether the value changed
 */
static bool ore_look_float(
    float *value,
    float next)
{
    bool result = *value != next;
    *value = next;

    return result;
}

/** Set an integer when it differs.
 *
 * @param value The value
 * @param next The value to set
 * @return Whether the value changed
 */
static bool ore_look_i32(
    int32_t *value,
    int32_t next)
{
    bool result = *value != next;
    *value = next;

    return result;
}

/** Turn the entries of an effect in the effects of a view on or off.
 *
 * @param view The view
 * @param effect The effect entity, 0 for none
 * @param enabled Whether the effect runs
 * @return Whether an entry changed
 */
static bool ore_look_effect(
    View *view,
    ecs_entity_t effect,
    bool enabled)
{
    ViewEffect *effects = ecs_vec_first_t(&view->effects, ViewEffect);
    int32_t i, count = ecs_vec_count(&view->effects);
    bool result = false;
    for (i = 0; effect && i < count; i ++) {
        if (effects[i].effect == effect && effects[i].enabled != enabled) {
            effects[i].enabled = enabled;
            result = true;
        }
    }

    return result;
}

/** Get the tier of OreQuality and the settings of the tiers.
 *
 * @param world The world
 * @param tiers Receives the settings of the tiers, the OreQualityTiers singleton
 * @return The tier, -1 without OreQuality or OreQualityTiers
 */
static int32_t ore_quality_tier(
    const ecs_world_t *world,
    const OreQualityTiers **tiers)
{
    const OreQuality *quality = ecs_singleton_get(world, OreQuality);
    int32_t result = quality ? (int32_t)quality->tier : -1;
    *tiers = ecs_singleton_get(world, OreQualityTiers);
    if (!*tiers) {
        result = -1;
    } else if (quality) {
        result = result < 0 ? 0 : result;
        result = result >= ORE_QUALITY_TIERS ? ORE_QUALITY_TIERS - 1 : result;
    }

    return result;
}

/** Apply a tier to a surface that does not render into a texture: its resolution scale.
 *
 * @param world The world
 * @param e The surface
 * @param s Its Surface
 * @param tiers The settings of the tiers
 * @param tier The tier
 */
static void ore_quality_surface(
    ecs_world_t *world,
    ecs_entity_t e,
    Surface *s,
    const OreQualityTiers *tiers,
    int32_t tier)
{
    if (!s->texture && ore_look_float(&s->resolution_scale, tiers->resolution_scale[tier])) {
        ecs_modified(world, e, Surface);
    }
}

/** Apply a tier to the world view of OreLook: its shadow map resolution and distance and
 * whether its Gtao and Bloom run.
 *
 * @param world The world
 * @param tiers The settings of the tiers
 * @param tier The tier
 */
static void ore_quality_view(
    ecs_world_t *world,
    const OreQualityTiers *tiers,
    int32_t tier)
{
    const OreLook *look = ecs_singleton_get(world, OreLook);
    View *view = look && look->view && ecs_is_alive(world, look->view) ?
        ecs_get_mut(world, look->view, View) : NULL;
    bool changed = false;
    if (view) {
        changed |= ore_look_i32(&view->shadows.resolution, tiers->shadow_resolution[tier]);
        changed |= ore_look_float(&view->shadows.max_distance, tiers->shadow_distance[tier]);
        changed |= ore_look_effect(view, look->gtao, tiers->gtao[tier]);
        changed |= ore_look_effect(view, look->bloom, tiers->bloom[tier]);
        if (changed) {
            ecs_modified(world, look->view, View);
        }
    }
}

/** Apply the tier of OreQuality when it or OreLook is set: the resolution scale of every
 * surface that does not render into a texture and the settings of the world view.
 *
 * @param it Iterator with the OreQuality or OreLook singleton
 */
static void OreQualityApply(
    ecs_iter_t *it)
{
    const OreQualityTiers *tiers;
    int32_t i, tier = ore_quality_tier(it->world, &tiers);
    ecs_iter_t surfaces;
    if (tier < 0) {
        goto done;
    }

    surfaces = ecs_each_id(it->world, ecs_id(Surface));
    while (ecs_each_next(&surfaces)) {
        Surface *s = ecs_field(&surfaces, Surface, 0);
        for (i = 0; i < surfaces.count; i ++) {
            ore_quality_surface(it->world, surfaces.entities[i], &s[i], tiers, tier);
        }
    }

    ore_quality_view(it->world, tiers, tier);
done:
    return;
}

/** Apply the tier of OreQuality to the surfaces that are set, so a surface created or reset
 * after the tier changed gets it.
 *
 * @param it Iterator over the surfaces
 */
static void OreQualitySurface(
    ecs_iter_t *it)
{
    Surface *s = ecs_field(it, Surface, 0);
    const OreQualityTiers *tiers;
    int32_t i, tier = ore_quality_tier(it->world, &tiers);
    for (i = 0; tier >= 0 && i < it->count; i ++) {
        ore_quality_surface(it->world, it->entities[i], &s[i], tiers, tier);
    }
}

/** Apply the tier of OreQuality to the world view of OreLook when a view is set, so the view
 * keeps the tier when it is set after the tier changed.
 *
 * @param it Iterator over the views
 */
static void OreQualityView(
    ecs_iter_t *it)
{
    const OreLook *look = ecs_singleton_get(it->world, OreLook);
    const OreQualityTiers *tiers;
    int32_t i, tier;
    for (i = 0; look && i < it->count; i ++) {
        if (it->entities[i] == look->view) {
            tier = ore_quality_tier(it->world, &tiers);
            if (tier >= 0) {
                ore_quality_view(it->world, tiers, tier);
            }
        }
    }
}

/** Drive the cloud shadows of the sun: the strength of its LightCookie, OreCloudShadow.strength
 * at the tiers with OreQualityTiers.cloud_shadows and 0 (no cookie) at the others, and its offset,
 * the drift of OreCloudShadow.velocity over OreClock.elapsed wrapped to the size of the cookie.
 *
 * The original's clouds drifted with the game's time, which stops while paused, so the drift
 * follows the clock of play, not the cookie's velocity, which box advances in every state: the
 * clouds stand still on the title, pause and end screens, and a restart starts them over.
 *
 * It runs every frame in every state and writes only what differs.
 *
 * @param it Iterator over the lights with a LightCookie and an OreCloudShadow, with the
 * OreQuality, OreClock and OreQualityTiers singletons
 */
static void OreCloudShadowApply(
    ecs_iter_t *it)
{
    LightCookie *cookie = ecs_field(it, LightCookie, 0);
    const OreCloudShadow *clouds = ecs_field(it, OreCloudShadow, 1);
    const OreQuality *quality = ecs_field(it, OreQuality, 2);
    const OreClock *clock = ecs_field(it, OreClock, 3);
    const OreQualityTiers *tiers = ecs_field(it, OreQualityTiers, 4);
    int32_t i, j, tier = (int32_t)quality->tier;
    tier = tier < 0 ? 0 : tier;
    tier = tier >= ORE_QUALITY_TIERS ? ORE_QUALITY_TIERS - 1 : tier;

    for (i = 0; i < it->count; i ++) {
        double size = cookie[i].size > 0 ? (double)cookie[i].size : 1.0;
        bool changed = ore_look_float(&cookie[i].strength,
            tiers->cloud_shadows[tier] ? clouds[i].strength : 0.0f);
        for (j = 0; j < 2; j ++) {
            double v = fmod((double)clouds[i].velocity[j] * (double)clock->elapsed, size);
            changed |= ore_look_float(&cookie[i].offset[j], (float)(v < 0 ? v + size : v));
        }

        if (changed) {
            ecs_modified(it->stage, it->entities[i], LightCookie);
        }
    }
}

/** Cycle the render quality tier down, High to Medium to Low and back to High, as the
 * original's pause screen button does.
 *
 * @param ctx Call context
 * @param argc Number of arguments
 * @param argv No arguments
 * @param future Resolves with whether there was a tier to cycle
 */
static void ore_cycle_quality(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_script_future_t *future)
{
    ecs_world_t *world = ctx->world;
    OreQuality *quality = ecs_singleton_get_mut(world, OreQuality);
    int32_t tier = 0;
    (void)argc;
    (void)argv;

    if (quality) {
        tier = (int32_t)quality->tier;
        tier = tier < 0 || tier >= ORE_QUALITY_TIERS ? ORE_QUALITY_TIERS - 1 : tier;
        quality->tier = (OreRenderQuality)((tier + ORE_QUALITY_TIERS - 1) % ORE_QUALITY_TIERS);
        ecs_singleton_modified(world, OreQuality);
    }

    box_script_resolve_bool(future, quality != NULL);
}

/** The oreelse.srgb(v) script function: the byte value from 0 to 255 box decodes to the linear
 * light v / 255 of a color byte v of the original, not rounded: the conversion of
 * tools/linear_colors.py for the world colors computed in script.
 *
 * @param ctx Call context
 * @param argc Number of arguments
 * @param argv The linear byte value
 * @param result Receives the sRGB encoded byte value
 */
static void ore_srgb_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    double c = *(double*)argv[0].ptr / 255.0;
    (void)ctx;
    (void)argc;
    c = c < 0.0 ? 0.0 : (c > 1.0 ? 1.0 : c);
    c = c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055;
    *(double*)result->ptr = c * 255.0;
}

void ore_look_import(
    ecs_world_t *world)
{
    ecs_entity_t module = ecs_get_scope(world);

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OreQualityApply" }),
        .query.terms = {{ .id = ecs_id(OreQuality), .src.id = EcsSelf, .inout = EcsIn }},
        .events = { EcsOnSet },
        .callback = OreQualityApply
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OreQualityLook" }),
        .query.terms = {{ .id = ecs_id(OreLook), .src.id = EcsSelf, .inout = EcsIn }},
        .events = { EcsOnSet },
        .callback = OreQualityApply
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OreQualitySurface" }),
        .query.terms = {{ .id = ecs_id(Surface), .src.id = EcsSelf, .inout = EcsInOut }},
        .events = { EcsOnSet },
        .callback = OreQualitySurface
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OreQualityView" }),
        .query.terms = {{ .id = ecs_id(View), .src.id = EcsSelf, .inout = EcsIn }},
        .events = { EcsOnSet },
        .callback = OreQualityView
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OreCloudShadowApply" }),
        .phase = EcsPreStore,
        .query.terms = {
            { .id = ecs_id(LightCookie), .inout = EcsInOut },
            { .id = ecs_id(OreCloudShadow), .inout = EcsIn },
            { .id = ecs_id(OreQuality), .src.id = ecs_id(OreQuality), .inout = EcsIn },
            { .id = ecs_id(OreClock), .src.id = ecs_id(OreClock), .inout = EcsIn },
            { .id = ecs_id(OreQualityTiers), .src.id = ecs_id(OreQualityTiers), .inout = EcsIn }
        },
        .callback = OreCloudShadowApply
    });

    ecs_async_function(world, {
        .name = "cycleQuality",
        .parent = module,
        .return_type = ecs_id(ecs_bool_t),
        .callback = ore_cycle_quality
    });

    ecs_function(world, {
        .name = "srgb",
        .parent = module,
        .return_type = ecs_id(ecs_f64_t),
        .params = {{ .name = "value", .type = ecs_id(ecs_f64_t) }},
        .callback = ore_srgb_function
    });

}
