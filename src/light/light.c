/**
 * @file light/light.c
 * @brief Registers the components of the box.light module and their defaults.
 */

#define BOX_LIGHT_IMPL
#include <box.h>

ECS_TAG_DECLARE(NoBake);

void BoxLightImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxLight);
    ECS_IMPORT(world, BoxTypes);

    ecs_set_name_prefix(world, "Light");
    ECS_META_COMPONENT(world, LightBakeMode);
    ecs_set_name_prefix(world, NULL);
    ECS_META_COMPONENT(world, DirectionalLight);
    ECS_META_COMPONENT(world, PointLight);
    ECS_META_COMPONENT(world, SpotLight);
    ECS_META_COMPONENT(world, AmbientLight);
    box_types_default(world, DirectionalLight, { .intensity = 1.0f, .bake = LightBakeModeMixed });
    box_types_default(world, PointLight, {
        .intensity = 1.0f, .range = 10.0f, .bake = LightBakeModeMixed,
        .shadows = false, .shadow_resolution = 512
    });
    box_types_default(world, SpotLight, {
        .intensity = 1.0f, .range = 10.0f, .inner_angle = 20.0f, .outer_angle = 30.0f,
        .bake = LightBakeModeMixed, .shadows = false, .shadow_resolution = 512
    });
    box_types_default(world, AmbientLight, {
        .sky = {118, 130, 149}, .ground = {79, 74, 68}, .intensity = 1.0f
    });
    ecs_set_name_prefix(world, "Light");
    ECS_META_COMPONENT(world, LightCookieProjection);
    ECS_META_COMPONENT(world, LightCookie);
    ecs_set_name_prefix(world, NULL);
    box_types_default(world, LightCookie, {
        .projection = LightCookieProjectionPlane, .size = 4000.0f, .height = 1500.0f,
        .threshold = 0.5f, .softness = 0.5f, .strength = 1.0f
    });
    ECS_META_COMPONENT(world, ShadowAtlas);
    box_types_default(world, ShadowAtlas, { .resolution = 2048, .min_tile = 64 });
    ecs_set_name_prefix(world, "Light");
    ECS_META_COMPONENT(world, LightBake);
    ECS_META_COMPONENT(world, LightBakeStatus);
    ecs_add_id(world, ecs_id(LightBakeStatus), RuntimeState);
    ecs_set_name_prefix(world, NULL);
    box_types_default(world, LightBake, {
        .probe_spacing = 2.0f,
        .bounces = 2,
        .capture_size = 16,
        .budget_ms = 2.0f,
        .bounds_padding = 1.0f,
        .light_threshold = 2.0f,
        .color_threshold = 0.05f,
        .compute = true
    });
    box_owned_hooks(world, LightBakeStatus, BOX_OWNED_STR(LightBakeStatus, error));
    ECS_TAG_DEFINE(world, NoBake);
    ECS_META_COMPONENT(world, ReflectionBake);
    box_types_default(world, ReflectionBake, {
        .resolution = 128,
        .budget_ms = 1.0f,
        .scene_probe = true,
        .scene_probe_height = 2.0f,
        .follow_distance = 16.0f,
        .follow_radius = 64.0f,
        .follow_blend = 0.5f,
        .light_threshold = 2.0f,
        .color_threshold = 0.05f
    });
    ECS_META_COMPONENT(world, ReflectionBakeStatus);
    ecs_add_id(world, ecs_id(ReflectionBakeStatus), RuntimeState);
    box_owned_hooks(world, ReflectionBakeStatus, BOX_OWNED_STR(ReflectionBakeStatus, error));
    ECS_META_COMPONENT(world, ReflectionProbe);
    box_types_default(world, ReflectionProbe, {
        .extent = {5.0f, 5.0f, 5.0f},
        .blend = 1.0f,
        .projection = {5.0f, 5.0f, 5.0f}
    });
    ECS_META_COMPONENT(world, PlanarReflection);
    box_types_default(world, PlanarReflection, {
        .resolution = 0.5f,
        .clip_offset = 0.02f,
        .distortion = 0.02f
    });
    ECS_META_COMPONENT(world, FogVolumeShape);
    ECS_META_COMPONENT(world, FogVolume);
    box_types_default(world, FogVolume, {
        .extent = {5.0f, 5.0f, 5.0f},
        .density = 0.1f,
        .color = {255, 255, 255},
        .absorption = 0.0f,
        .asymmetry = 0.3f,
        .edge_fade = 1.0f,
        .sun_inscatter = 1.0f,
        .ambient_inscatter = 1.0f,
        .light_inscatter = 1.0f,
        .noise_strength = 0.0f,
        .noise_scale = 4.0f,
        .wind = {0.0f, 0.0f, 0.0f},
        .shape = FogVolumeBox,
        .height_falloff = 0.0f,
        .edge_noise = 0.0f
    });
    ECS_META_COMPONENT(world, StarField);
    box_types_default(world, StarField, {
        .count = 20000,
        .seed = 1,
        .brightness = 6.0f,
        .falloff = 4.0f,
        .size = 1.5f,
        .temperature_min = 3000.0f,
        .temperature_max = 12000.0f,
        .saturation = 0.6f,
        .band = 0.4f,
        .band_width = 8.0f
    });
    ECS_META_COMPONENT(world, EnvironmentFilter);
    ECS_META_COMPONENT(world, Environment);
    box_types_default(world, Environment, { .resolution = 256, .filter = EnvironmentFilterGgx });
    ECS_META_COMPONENT(world, EnvironmentStatus);
    ecs_add_id(world, ecs_id(EnvironmentStatus), RuntimeState);
    box_owned_hooks(world, EnvironmentStatus, BOX_OWNED_STR(EnvironmentStatus, error));
    ECS_META_COMPONENT(world, EnvironmentImage);
    box_owned_hooks(world, EnvironmentImage, BOX_OWNED_STR(EnvironmentImage, path));
    ecs_add_pair(world, ecs_id(EnvironmentImage), EcsWith, ecs_id(Environment));

    box_types_status(world, ecs_id(LightBake), ecs_id(LightBakeStatus));
    box_types_status(world, ecs_id(ReflectionBake), ecs_id(ReflectionBakeStatus));
    box_types_status(world, ecs_id(Environment), ecs_id(EnvironmentStatus));
}
