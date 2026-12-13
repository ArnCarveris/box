/**
 * @file Defaults.c
 * @brief Tests for the values the renderer components construct with, one world per area.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"

void Defaults_atmosphere(void) {
    // atmosphere/settings
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);

    ecs_add(world, e, Atmosphere);
    const Atmosphere *a = ecs_get(world, e, Atmosphere);
    test_assert(a != NULL);
    test_uint(a->sun, 0);
    test_uint(a->moon, 0);
    test_flt(a->medium.planet_radius, 6360);
    test_flt(a->medium.thickness, 100);
    test_flt(a->ground_altitude, 0.5f);
    test_flt(a->sea_level, 0);
    test_flt(a->units_per_km, 1000);
    test_flt(a->medium.rayleigh.scale_height, 8);
    test_flt(a->medium.rayleigh.scattering_scale, 1);
    test_flt(a->medium.mie.scale_height, 1.2f);
    test_flt(a->medium.mie.anisotropy, 0.8f);
    test_flt(a->medium.mie.scattering_scale, 1);
    test_int(a->medium.mie.tint.r, 255);
    test_int(a->medium.mie.tint.g, 255);
    test_int(a->medium.mie.tint.b, 255);
    test_flt(a->medium.ozone_scale, 1);
    test_int(a->medium.ground_albedo.r, 77);
    test_int(a->medium.ground_albedo.g, 77);
    test_int(a->medium.ground_albedo.b, 77);
    test_int(a->night_tint.r, 70);
    test_int(a->night_tint.g, 110);
    test_int(a->night_tint.b, 230);
    test_flt(a->night_intensity, 0.003f);
    test_flt(a->sun_disk_intensity, 1);
    test_flt(a->sun_radius, 0.266f);
    test_flt(a->moon_disk_intensity, 1);
    test_flt(a->moon_radius, 0.259f);
    test_flt(a->moon_albedo, 0.12f);
    test_flt(a->earthshine, 0);
    test_flt(a->aerial_distance, 32);
    test_flt(a->aerial_intensity, 1);
    test_flt(a->ibl_update_angle, 0.5f);

    ecs_add(world, e, PlanetAtmosphere);
    const PlanetAtmosphere *p = ecs_get(world, e, PlanetAtmosphere);
    test_assert(p != NULL);
    test_uint(p->sun, 0);
    test_flt(p->radius, 1.0f);
    test_flt(p->medium.planet_radius, 6360.0f);
    test_flt(p->medium.thickness, 100.0f);
    test_flt(p->medium.rayleigh.scale_height, 8.0f);
    test_flt(p->medium.rayleigh.scattering_scale, 1.0f);
    test_flt(p->medium.mie.scale_height, 1.2f);
    test_flt(p->medium.mie.anisotropy, 0.8f);
    test_flt(p->medium.mie.scattering_scale, 1.0f);
    test_int(p->medium.mie.tint.r, 255);
    test_flt(p->medium.ozone_scale, 1.0f);
    test_int(p->medium.ground_albedo.r, 77);
    test_flt(p->intensity, 1.0f);
    test_flt(p->sun_radius, 0.266f);

    ecs_add(world, e, HeightFog);
    test_uint(ecs_get(world, e, HeightFog)->atmosphere, 0);
    test_flt(ecs_get(world, e, HeightFog)->density, 0.1f);

    ecs_add(world, e, CloudLayer);
    const CloudLayer *c = ecs_get(world, e, CloudLayer);
    test_assert(c != NULL);
    test_uint(c->texture, 0);
    test_flt(c->size, 4000.0f);
    test_flt(c->altitude, 1500.0f);
    test_flt(c->offset[0], 0.0f);
    test_flt(c->offset[1], 0.0f);
    test_flt(c->velocity[0], 0.0f);
    test_flt(c->velocity[1], 0.0f);
    test_flt(c->threshold, 0.55f);
    test_flt(c->softness, 0.15f);
    test_flt(c->density, 1.0f);
    test_int(c->tint.r, 255);
    test_int(c->tint.g, 255);
    test_int(c->tint.b, 255);

    ecs_add(world, e, TimeOfDay);
    const TimeOfDay *t = ecs_get(world, e, TimeOfDay);
    test_assert(t != NULL);
    test_flt(t->hour, 12);
    test_int(t->day_of_year, 80);
    test_flt(t->latitude, 45);
    test_flt(t->north, 0);
    test_flt(t->time_scale, 0);
    test_flt(t->moon_offset, 0);
    test_uint(t->sun, 0);
    test_uint(t->moon, 0);

    ecs_add(world, e, Wind);
    const Wind *w = ecs_get(world, e, Wind);
    test_assert(w != NULL);
    test_flt(w->direction[0], 1);
    test_flt(w->direction[1], 0);
    test_flt(w->speed, 0);
    test_flt(w->gust, 0.5f);
    test_flt(w->gust_scale, 20);
    const WindStatus *ws = ecs_get(world, e, WindStatus);
    test_assert(ws != NULL);
    test_assert(ws->offset_x == 0.0);
    test_assert(ws->offset_z == 0.0);
    test_assert(ws->sway == 0.0);
    test_assert(ws->time == 0.0);
    test_assert(ws->clock == 0.0);

    ecs_fini(world);
}

void Defaults_light(void) {
    // environment/settings
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);

    ecs_add(world, e, Environment);
    const Environment *env = ecs_get(world, e, Environment);
    test_int(env->resolution, 256);
    test_int(env->filter, EnvironmentFilterGgx);
    test_assert(ecs_has(world, e, EnvironmentStatus));
    ecs_remove(world, e, Environment);
    test_assert(!ecs_has(world, e, EnvironmentStatus));

    ecs_entity_t image = ecs_new(world);
    ecs_set(world, image, EnvironmentImage, {.path = "test/assets/environments/axes.hdr"});
    test_assert(ecs_has(world, image, Environment));
    test_assert(ecs_has(world, image, EnvironmentStatus));
    test_int(ecs_get(world, image, Environment)->resolution, 256);

    ecs_add(world, e, FogVolume);
    const FogVolume *f = ecs_get(world, e, FogVolume);
    test_assert(f != NULL);
    test_flt(f->extent[0], 5);
    test_flt(f->extent[1], 5);
    test_flt(f->extent[2], 5);
    test_flt(f->density, 0.1f);
    test_int(f->color.r, 255);
    test_int(f->color.g, 255);
    test_int(f->color.b, 255);
    test_flt(f->absorption, 0);
    test_flt(f->asymmetry, 0.3f);
    test_flt(f->edge_fade, 1);
    test_flt(f->sun_inscatter, 1);
    test_flt(f->ambient_inscatter, 1);
    test_flt(f->light_inscatter, 1);
    test_flt(f->noise_strength, 0);
    test_flt(f->noise_scale, 4);
    test_flt(f->wind[0], 0);
    test_flt(f->wind[1], 0);
    test_flt(f->wind[2], 0);
    test_int(f->shape, FogVolumeBox);
    test_flt(f->height_falloff, 0);
    test_flt(f->edge_noise, 0);

    ecs_add(world, e, ReflectionBake);
    const ReflectionBake *bake = ecs_get(world, e, ReflectionBake);
    test_assert(bake != NULL);
    test_int(bake->resolution, 128);
    test_flt(bake->budget_ms, 1);
    test_bool(bake->scene_probe, true);
    test_flt(bake->scene_probe_height, 2);

    ecs_entity_t probe_e = ecs_new(world);
    ecs_add(world, probe_e, ReflectionProbe);
    const ReflectionProbe *probe = ecs_get(world, probe_e, ReflectionProbe);
    test_assert(probe != NULL);
    test_flt(probe->extent[0], 5);
    test_flt(probe->extent[1], 5);
    test_flt(probe->extent[2], 5);
    test_flt(probe->blend, 1);
    test_int(probe->priority, 0);
    test_flt(probe->projection[0], 5);
    test_flt(probe->projection[1], 5);
    test_flt(probe->projection[2], 5);
    test_flt(probe->offset[0], 0);
    test_flt(probe->offset[1], 0);
    test_flt(probe->offset[2], 0);

    ecs_add(world, e, ShadowAtlas);
    test_int(ecs_get(world, e, ShadowAtlas)->resolution, 2048);
    test_int(ecs_get(world, e, ShadowAtlas)->min_tile, 64);

    ecs_entity_t spot = ecs_new(world);
    ecs_add(world, spot, SpotLight);
    test_bool(ecs_get(world, spot, SpotLight)->shadows, false);
    test_int(ecs_get(world, spot, SpotLight)->shadow_resolution, 512);

    ecs_add(world, e, StarField);
    const StarField *s = ecs_get(world, e, StarField);
    test_assert(s != NULL);
    test_int(s->count, 20000);
    test_int(s->seed, 1);
    test_flt(s->brightness, 6);
    test_flt(s->falloff, 4);
    test_flt(s->size, 1.5f);
    test_flt(s->temperature_min, 3000);
    test_flt(s->temperature_max, 12000);
    test_flt(s->saturation, 0.6f);
    test_flt(s->band, 0.4f);
    test_flt(s->band_width, 8);

    ecs_add(world, e, PlanarReflection);
    const PlanarReflection *pr = ecs_get(world, e, PlanarReflection);
    test_assert(pr != NULL);
    test_flt(pr->resolution, 0.5f);
    test_flt(pr->clip_offset, 0.02f);
    test_flt(pr->distortion, 0.02f);

    ecs_fini(world);
}

void Defaults_material(void) {
    // materials/pbr
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);

    ecs_add(world, e, ClearCoat);
    test_flt(ecs_get(world, e, ClearCoat)->strength, 1);
    test_flt(ecs_get(world, e, ClearCoat)->roughness, 0);

    ecs_add(world, e, DiffuseTransmission);
    const DiffuseTransmission *d = ecs_get(world, e, DiffuseTransmission);
    test_flt(d->factor, 0.5f);
    test_uint(d->color.r, 255);
    test_uint(d->color.g, 255);
    test_uint(d->color.b, 255);
    test_flt(d->thickness, 0);
    test_flt(d->blur, 0);

    ecs_add(world, e, Distortion);
    test_flt(ecs_get(world, e, Distortion)->strength, 0.004f);
    test_flt(ecs_get(world, e, Distortion)->scale, 1);
    test_flt(ecs_get(world, e, Distortion)->speed, 0.5f);

    ecs_add(world, e, Fresnel);
    const Fresnel *fr = ecs_get(world, e, Fresnel);
    test_uint(fr->color.r, 255);
    test_uint(fr->color.g, 255);
    test_uint(fr->color.b, 255);
    test_flt(fr->strength, 1);
    test_flt(fr->power, 5);
    test_flt(fr->bias, 0);
    test_flt(fr->opacity, 0);

    ecs_add(world, e, Sheen);
    test_uint(ecs_get(world, e, Sheen)->color.r, 255);
    test_uint(ecs_get(world, e, Sheen)->color.g, 255);
    test_uint(ecs_get(world, e, Sheen)->color.b, 255);
    test_flt(ecs_get(world, e, Sheen)->roughness, 0.5f);

    ecs_add(world, e, SpecularAnisotropy);
    test_flt(ecs_get(world, e, SpecularAnisotropy)->strength, 1);
    test_flt(ecs_get(world, e, SpecularAnisotropy)->rotation, 0);

    ecs_add(world, e, TextureMapping);
    test_int(ecs_get(world, e, TextureMapping)->mode, MappingUv);
    test_flt(ecs_get(world, e, TextureMapping)->size, 1);
    test_flt(ecs_get(world, e, TextureMapping)->blend, 0);

    ecs_add(world, e, TextureScroll);
    const TextureScroll *ts = ecs_get(world, e, TextureScroll);
    test_flt(ts->velocity[0], 0);
    test_flt(ts->velocity[1], 0);
    test_flt(ts->normal_velocity[0], 0);
    test_flt(ts->normal_velocity[1], 0);

    ecs_add(world, e, Transmission);
    const Transmission *t = ecs_get(world, e, Transmission);
    test_flt(t->transmission_factor, 0);
    test_flt(t->ior, 1.5f);
    test_flt(t->thickness_factor, 0);
    test_flt(t->attenuation_distance, 1e10f);
    test_int(t->attenuation_color.r, 255);
    test_int(t->attenuation_color.g, 255);
    test_int(t->attenuation_color.b, 255);

    ecs_add(world, e, WindSway);
    const WindSway *sw = ecs_get(world, e, WindSway);
    test_flt(sw->bend, 0);
    test_flt(sw->height, 1);
    test_flt(sw->base, 0);
    test_flt(sw->flutter, 0);
    test_flt(sw->flutter_frequency, 2);
    test_flt(sw->flutter_reach, 0.3f);
    test_bool(sw->pivots, false);
    test_flt(sw->branch, 0);
    test_flt(sw->branch_frequency, 0.5f);
    test_bool(sw->foliage, false);
    test_bool(sw->local_base, false);

    ecs_add(world, e, VertexReveal);
    const VertexReveal *r = ecs_get(world, e, VertexReveal);
    test_int(r->channel, 0);
    test_flt(r->threshold, 0);
    test_flt(r->softness, 0);
    test_bool(r->invert, false);

    ecs_add(world, e, VertexOcclusion);
    test_int(ecs_get(world, e, VertexOcclusion)->channel, BOX_MESH_DATA_OCCLUSION);
    test_flt(ecs_get(world, e, VertexOcclusion)->strength, 1);

    ecs_entity_t components[] = {
        ecs_id(ClearCoat), ecs_id(DiffuseTransmission), ecs_id(Distortion), ecs_id(Fresnel),
        ecs_id(Sheen), ecs_id(SpecularAnisotropy), ecs_id(TextureMapping),
        ecs_id(TextureScroll), ecs_id(WindSway), ecs_id(VertexReveal), ecs_id(VertexOcclusion),
        ecs_id(Water)
    };
    int32_t i;
    for (i = 0; i < (int32_t)(sizeof(components) / sizeof(components[0])); i ++) {
        ecs_entity_t m = ecs_new(world);
        ecs_add_id(world, m, components[i]);
        test_bool(ecs_owns(world, m, MaterialId), true);
    }

    ecs_entity_t layer = ecs_new(world);
    ecs_add(world, layer, TextureLayer);
    const TextureLayer *l = ecs_get(world, layer, TextureLayer);
    test_flt(l->amount, 1);
    test_flt(l->direction[0], 0);
    test_flt(l->direction[1], 1);
    test_flt(l->direction[2], 0);
    test_flt(l->facing, 0);
    test_uint(l->mask, 0);
    test_flt(l->cavity, 0);
    test_flt(l->contrast, 8);
    test_int(l->albedo, LayerMix);
    test_int(l->roughness, LayerMix);
    test_int(l->metallic, LayerKeep);
    test_int(l->occlusion, LayerKeep);
    test_flt(l->normal, 0);
    test_flt(l->porosity, 0);
    test_bool(ecs_has(world, layer, MaterialId), false);
    ecs_add(world, layer, TextureLayers);
    test_uint(ecs_get(world, layer, TextureLayers)->layers[0], 0);
    test_uint(ecs_get(world, layer, TextureLayers)->layers[3], 0);

    ecs_fini(world);
}

void Defaults_water(void) {
    // materials/water
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);

    ecs_add(world, e, Water);
    const Water *w = ecs_get(world, e, Water);
    test_assert(w != NULL);
    test_uint(w->shallow_color.r, 60);
    test_uint(w->shallow_color.g, 170);
    test_uint(w->shallow_color.b, 160);
    test_uint(w->deep_color.r, 8);
    test_uint(w->deep_color.g, 40);
    test_uint(w->deep_color.b, 64);
    test_flt(w->depth, 3);
    test_flt(w->visibility, 2);
    test_uint(w->absorption.r, 255);
    test_uint(w->absorption.g, 255);
    test_uint(w->absorption.b, 255);
    test_flt(w->refraction, 0.02f);
    test_uint(w->foam_color.r, 240);
    test_uint(w->foam_color.g, 245);
    test_uint(w->foam_color.b, 245);
    test_flt(w->foam_width, 0.3f);
    test_uint(w->foam_texture, 0);
    test_flt(w->foam_scale, 1);
    test_flt(w->ripple_scale, 0);
    test_flt(w->ripple_velocity[0], 0);
    test_flt(w->ripple_velocity[1], 0);
    test_uint(w->scatter_color.r, 40);
    test_uint(w->scatter_color.g, 200);
    test_uint(w->scatter_color.b, 170);
    test_flt(w->scatter, 0);
    test_flt(w->shore_period, 0);
    test_flt(w->shore_reach, 0.3f);

    ecs_add(world, e, WaterCaustics);
    const WaterCaustics *c = ecs_get(world, e, WaterCaustics);
    test_flt(c->strength, 1);
    test_flt(c->scale, 1);
    test_flt(c->speed, 0.5f);
    test_flt(c->depth, 2);

    ecs_add(world, e, WaterRipples);
    const WaterRipples *r = ecs_get(world, e, WaterRipples);
    test_flt(r->size, 32);
    test_int(r->resolution, 256);
    test_uint(r->follow, 0);
    test_flt(r->wave_speed, 2);
    test_flt(r->damping, 0.5f);
    test_flt(r->strength, 1);
    test_flt(r->foam_decay, 0.4f);
    test_flt(r->foam_spread, 0.02f);
    test_flt(r->crest_foam, 0);

    ecs_add(world, e, RippleSource);
    const RippleSource *rs = ecs_get(world, e, RippleSource);
    test_flt(rs->extents[0], 0.5f);
    test_flt(rs->extents[1], 0.5f);
    test_flt(rs->strength, 1);
    test_flt(rs->foam, 0);

    ecs_add(world, e, WaterSpectrum);
    const WaterSpectrum *s = ecs_get(world, e, WaterSpectrum);
    test_flt(s->wind_speed, 4);
    test_flt(s->wind_direction[0], 1);
    test_flt(s->wind_direction[1], 0);
    test_flt(s->size, 32);
    test_int(s->cascades, 2);
    test_int(s->resolution, 128);
    test_flt(s->directionality, BOX_MATERIAL_SPECTRUM_DIRECTIONALITY);
    test_flt(s->amplitude, 1);
    test_uint(s->seed, 0);
    test_flt(s->detail, BOX_MATERIAL_SPECTRUM_DETAIL);

    ecs_add(world, e, WaterWaves);
    const WaterWaves *waves = ecs_get(world, e, WaterWaves);
    test_flt(waves->detail, 1);
    int32_t i;
    for (i = 0; i < BOX_MATERIAL_WATER_WAVES; i ++) {
        test_flt(waves->waves[i].direction[0], 0);
        test_flt(waves->waves[i].direction[1], 0);
        test_flt(waves->waves[i].wavelength, 0);
        test_flt(waves->waves[i].amplitude, 0);
        test_flt(waves->waves[i].steepness, 0);
        test_flt(waves->waves[i].speed, 0);
    }

    ecs_add(world, e, WaterFlow);
    test_flt(ecs_get(world, e, WaterFlow)->velocity[0], 0);
    test_flt(ecs_get(world, e, WaterFlow)->velocity[1], 0);
    test_bool(ecs_get(world, e, WaterFlow)->textures, false);

    ecs_fini(world);
}

void Defaults_view(void) {
    // renderer/views
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);

    ecs_add(world, e, View);
    const View *v = ecs_get(world, e, View);
    test_assert(v != NULL);
    test_int(v->order, 0);
    test_int(v->lod.levels, 0);
    for (int32_t i = 0; i < BOX_LOD_LEVELS_MAX; i ++) {
        test_flt(v->lod.distances[i], 0.0f);
    }

    test_bool(v->lighting.atmosphere, true);
    test_bool(v->lighting.reflections, true);
    test_bool(v->lighting.baked, true);
    test_bool(v->lighting.fog_volumes, true);
    test_flt(v->lighting.fog_distance, 100);
    test_uint(v->lighting.environment.source, 0);
    test_flt(v->lighting.environment.intensity, 1);
    test_flt(v->lighting.environment.yaw, 0);
    test_bool(v->lighting.environment.background, false);

    const GridSettings *g = &v->debug.grid;
    test_bool(g->enabled, false);
    test_flt(g->height, 0);
    test_flt(g->cell_size, 1);
    test_int(g->major_every, 10);
    test_flt(g->fade_distance, 100);
    test_flt(g->line_width, 1);
    test_int(g->color.r, 128);
    test_int(g->color.g, 128);
    test_int(g->color.b, 128);
    test_int(g->color.a, 128);
    test_int(g->major_color.r, 128);
    test_int(g->major_color.g, 128);
    test_int(g->major_color.b, 128);
    test_int(g->major_color.a, 200);
    test_bool(v->debug.light_probes, false);
    test_bool(v->debug.reflection_probes, false);
    test_flt(v->debug.probe_size, 0);

    const BvhDebug *b = &v->debug.bvh;
    test_bool(b->static_tree, false);
    test_bool(b->dynamic_tree, false);
    test_bool(b->ui_tree, false);
    test_bool(b->mover_trees, false);
    test_bool(b->leaves, true);
    test_int(b->levels, 0);

    test_int(v->debug.wireframe, WireframeOff);
    test_int(v->debug.wireframe_color.r, 255);
    test_int(v->debug.wireframe_color.g, 255);
    test_int(v->debug.wireframe_color.b, 255);
    test_int(v->debug.wireframe_color.a, 200);
    test_flt(v->debug.wireframe_width, 1);

    ecs_singleton_add(world, Scene);
    test_bool(ecs_singleton_get(world, Scene)->shader_features.Extended.distortion, false);

    ecs_add(world, e, TextureReadback);
    test_int(ecs_get(world, e, TextureReadback)->level, 0);
    test_bool(ecs_get(world, e, TextureReadback)->keep, true);

    ecs_fini(world);
}
