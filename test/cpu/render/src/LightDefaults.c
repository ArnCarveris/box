/**
 * @file LightDefaults.c
 * @brief Tests for the defaults of the light components, LightCookie and LightBake, and for the
 * LightBakeStatus that follows LightBake.
 */

#include <box.h>
#include <bake_test.h>

void LightDefaults_bake_settings(void) {
    // baked_lighting/bake_settings
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script_run(world, "defaults",
        "using box.light\n"
        "using box.view\n"
        "scene {\n Scene: {}\n Bake: {}\n}\n"
        "custom {\n Scene: {}\n Bake: {probe_spacing: 4, bounces: 3, capture_size: 32, "
        "budget_ms: 5, bounds_padding: 2, compute: false}\n}\n"
        "zero {\n Scene: {}\n Bake: {bounces: 0, budget_ms: 0, probe_spacing: 0, "
        "capture_size: 0, bounds_padding: 0}\n}\n"
        "view { View: {} }\n"
        "off { View: {lighting: {enabled: true, baked: false}} }\n", NULL) == 0);

    const LightBake *bake = ecs_get(world, ecs_lookup(world, "scene"), LightBake);
    test_assert(bake != NULL);
    test_flt(bake->probe_spacing, 2);
    test_int(bake->bounces, 2);
    test_int(bake->capture_size, 16);
    test_flt(bake->budget_ms, 2);
    test_flt(bake->bounds_padding, 1);
    test_bool(bake->compute, true);

    bake = ecs_get(world, ecs_lookup(world, "custom"), LightBake);
    test_assert(bake != NULL);
    test_flt(bake->probe_spacing, 4);
    test_int(bake->bounces, 3);
    test_int(bake->capture_size, 32);
    test_flt(bake->budget_ms, 5);
    test_flt(bake->bounds_padding, 2);
    test_bool(bake->compute, false);

    bake = ecs_get(world, ecs_lookup(world, "zero"), LightBake);
    test_assert(bake != NULL);
    test_int(bake->bounces, 0);
    test_flt(bake->budget_ms, 0);
    test_flt(bake->probe_spacing, 0);
    test_int(bake->capture_size, 0);
    test_flt(bake->bounds_padding, 0);

    ecs_entity_t added = ecs_new(world);
    ecs_add(world, added, LightBake);
    bake = ecs_get(world, added, LightBake);
    test_assert(bake != NULL);
    test_flt(bake->probe_spacing, 2);
    test_int(bake->bounces, 2);
    test_int(bake->capture_size, 16);
    test_flt(bake->budget_ms, 2);
    test_flt(bake->bounds_padding, 1);
    test_bool(bake->compute, true);
    test_bool(ecs_get(world, added, LightBakeStatus)->held, false);

    ecs_entity_t literal = ecs_new(world);
    ecs_set(world, literal, LightBake, {0});
    bake = ecs_get(world, literal, LightBake);
    test_int(bake->bounces, 0);
    test_flt(bake->budget_ms, 0);
    test_flt(bake->probe_spacing, 0);

    const View *view = ecs_get(world, ecs_lookup(world, "view"), View);
    test_assert(view != NULL);
    test_bool(view->lighting.enabled, true);
    test_bool(view->lighting.baked, true);
    view = ecs_get(world, ecs_lookup(world, "off"), View);
    test_bool(view->lighting.enabled, true);
    test_bool(view->lighting.baked, false);

    ecs_entity_t view_literal = ecs_new(world);
    ecs_set(world, view_literal, View, {.lighting.enabled = true});
    test_bool(ecs_get(world, view_literal, View)->lighting.baked, false);

    ecs_entity_t view_added = ecs_new(world);
    ecs_add(world, view_added, View);
    test_bool(ecs_get(world, view_added, View)->lighting.baked, true);

    ecs_fini(world);
}

void LightDefaults_bake_status(void) {
    // baked_lighting/bake_settings
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t scene = ecs_new(world);
    ecs_set_ptr(world, scene, Scene, ecs_singleton_get(world, Scene)
        ? ecs_singleton_get(world, Scene) : &(Scene){0});
    test_assert(!ecs_has(world, scene, LightBakeStatus));

    ecs_add(world, scene, LightBake);
    test_assert(ecs_has(world, scene, LightBakeStatus));
    const LightBakeStatus *status = ecs_get(world, scene, LightBakeStatus);
    test_int(status->probes, 0);
    test_int(status->baked, 0);
    test_int(status->pass, 0);
    test_bool(status->converged, false);

    ecs_remove(world, scene, LightBake);
    test_assert(!ecs_has(world, scene, LightBakeStatus));

    ecs_set(world, scene, LightBake, {.bounces = 1, .compute = true});
    test_assert(ecs_has(world, scene, LightBakeStatus));

    test_assert(ecs_script_run(world, "status",
        "using box.light\n"
        "using box.view\n"
        "other {\n Scene: {}\n Bake: {}\n}\n", NULL) == 0);
    test_assert(ecs_has(world, ecs_lookup(world, "other"), LightBakeStatus));
    ecs_delete(world, scene);

    ecs_singleton_set(world, LightBake, {.probe_spacing = 3, .bounces = 1, .compute = true});
    test_assert(ecs_has(world, ecs_id(LightBake), LightBakeStatus));
    test_flt(ecs_singleton_get(world, LightBake)->probe_spacing, 3);

    ecs_singleton_remove(world, LightBake);
    test_assert(!ecs_has(world, ecs_id(LightBake), LightBakeStatus));

    ecs_fini(world);
}

void LightDefaults_light_components(void) {
    // lighting/lights
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script_run(world, "defaults",
        "using box.light\n"
        "using box.view\n"
        "point { PointLight: {range: 5} }\n"
        "spot { SpotLight: {intensity: 2} }\n"
        "sun { DirectionalLight: {} }\n"
        "ambient { AmbientLight: {intensity: 0.5} }\n"
        "view { View: {} }\n"
        "realtime { PointLight: {bake: Realtime} }\n"
        "baked { SpotLight: {bake: Baked} }\n"
        "mixed { DirectionalLight: {bake: Mixed} }\n", NULL) == 0);

    const PointLight *point = ecs_get(world, ecs_lookup(world, "point"), PointLight);
    test_assert(point != NULL);
    test_flt(point->intensity, 1);
    test_flt(point->range, 5);
    test_bool(point->shadows, false);
    test_int(point->shadow_resolution, 512);
    test_int(point->bake, LightBakeModeMixed);
    const SpotLight *spot = ecs_get(world, ecs_lookup(world, "spot"), SpotLight);
    test_assert(spot != NULL);
    test_flt(spot->intensity, 2);
    test_flt(spot->range, 10);
    test_flt(spot->inner_angle, 20);
    test_flt(spot->outer_angle, 30);
    test_bool(spot->shadows, false);
    test_int(spot->shadow_resolution, 512);
    test_int(spot->bake, LightBakeModeMixed);
    const DirectionalLight *sun = ecs_get(world, ecs_lookup(world, "sun"), DirectionalLight);
    test_assert(sun != NULL);
    test_flt(sun->intensity, 1);
    test_int(sun->bake, LightBakeModeMixed);
    const AmbientLight *ambient = ecs_get(world, ecs_lookup(world, "ambient"), AmbientLight);
    test_assert(ambient != NULL);
    test_flt(ambient->intensity, 0.5f);
    test_assert(ambient->sky.b > ambient->sky.r);
    const View *view = ecs_get(world, ecs_lookup(world, "view"), View);
    test_assert(view != NULL);
    test_bool(view->lighting.enabled, true);

    test_int(ecs_get(world, ecs_lookup(world, "realtime"), PointLight)->bake,
        LightBakeModeRealtime);
    test_int(ecs_get(world, ecs_lookup(world, "baked"), SpotLight)->bake, LightBakeModeBaked);
    test_int(ecs_get(world, ecs_lookup(world, "mixed"), DirectionalLight)->bake,
        LightBakeModeMixed);

    ecs_entity_t literal = ecs_new(world);
    ecs_add(world, literal, SpotLight);
    ecs_set(world, literal, Position, {0, 0, 0});
    test_bool(ecs_get(world, literal, SpotLight)->shadows, false);
    test_int(ecs_get(world, literal, SpotLight)->shadow_resolution, 512);
    ecs_entity_t bulb = ecs_new(world);
    ecs_add(world, bulb, PointLight);
    ecs_set(world, bulb, Position, {0, 0, 0});
    test_bool(ecs_get(world, bulb, PointLight)->shadows, false);
    test_int(ecs_get(world, bulb, PointLight)->shadow_resolution, 512);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, PointLight, {.intensity = 2 * GLM_PIf, .range = 5});
    ecs_set(world, e, Position, {0, 0, 0});
    test_int(ecs_get(world, e, PointLight)->bake, LightBakeModeMixed);
    ecs_add(world, e, SpotLight);
    test_int(ecs_get(world, e, SpotLight)->bake, LightBakeModeMixed);

    ecs_fini(world);
}

void LightDefaults_cookie(void) {
    // lighting/light_cookie
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t sun = ecs_new(world);
    ecs_add(world, sun, DirectionalLight);
    ecs_add(world, sun, LightCookie);
    const LightCookie *c = ecs_get(world, sun, LightCookie);
    test_assert(c != NULL);
    test_uint(c->texture, 0);
    test_int(c->projection, LightCookieProjectionPlane);
    test_flt(c->size, 4000);
    test_flt(c->height, 1500);
    test_flt(c->offset[0], 0);
    test_flt(c->offset[1], 0);
    test_flt(c->velocity[0], 0);
    test_flt(c->velocity[1], 0);
    test_flt(c->threshold, 0.5f);
    test_flt(c->softness, 0.5f);
    test_flt(c->strength, 1);

    test_assert(ecs_script_run(world, "cookie",
        "using box.light\n"
        "moon { DirectionalLight: {}\n Cookie: {projection: Light, size: 8} }\n",
        NULL) == 0);
    c = ecs_get(world, ecs_lookup(world, "moon"), LightCookie);
    test_int(c->projection, LightCookieProjectionLight);
    test_flt(c->size, 8);
    test_flt(c->height, 1500);
    test_flt(c->strength, 1);

    ecs_fini(world);
}
