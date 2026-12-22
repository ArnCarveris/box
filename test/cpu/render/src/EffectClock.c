/**
 * @file EffectClock.c
 * @brief Tests for the EffectClock: the effect time it advances, the packet time of the effects,
 * and the wind, particle previews and redraws it holds while paused.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include "particles.h"
#include <box_render_null.h>

void EffectClock_advances_and_pauses(void) {
    // renderer/effects
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_progress(world, 0.5f);
    test_flt(box_effect_delta(world), 0.5f);
    test_flt(box_effect_time(world), 0.5);
    ecs_singleton_set(world, EffectClock, {.paused = true});
    ecs_progress(world, 0.5f);
    box_render_sync(world);
    test_flt(box_effect_delta(world), 0.0f);
    test_flt(box_effect_time(world), 0.5);
    test_flt(null->last.effect_time, 0.5);
    test_flt(null->last.effect_delta, 0.0f);
    test_assert(null->last.time > 0.9);

    ecs_singleton_set(world, EffectClock, {.paused = false});
    ecs_progress(world, 0.25f);
    test_flt(box_effect_time(world), 0.75);

    ecs_fini(world);
    box_render_null_free(null);
}

void EffectClock_paused_holds_wind(void) {
    // renderer/effects
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_singleton_set(world, Wind, {.direction = {1, 0}, .speed = 4});
    ecs_progress(world, 0.5f);
    ecs_progress(world, 0.5f);
    const WindStatus *status = ecs_get(world, ecs_id(Wind), WindStatus);
    test_assert(status != NULL);
    double time = status->time, offset = status->offset_x;
    test_assert(time > 0);
    ecs_singleton_set(world, EffectClock, {.paused = true});
    ecs_progress(world, 0.5f);
    ecs_progress(world, 0.5f);
    status = ecs_get(world, ecs_id(Wind), WindStatus);
    test_flt(status->time, time);
    test_flt(status->offset_x, offset);

    ecs_fini(world);
    box_render_null_free(null);
}

void EffectClock_paused_holds_particle_preview(void) {
    // renderer/effects
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_singleton_set(world, GameClock, {.paused = true, .scale = 1});
    ecs_singleton_set(world, ParticlePreview, {.enabled = true});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, ParticleEmitter, {.max = 16, .rate = 10, .lifetime = {1, 2}});
    for (int32_t i = 0; i < 3; i ++) {
        ecs_progress(world, 0.1f);
    }

    box_render_sync(world);
    test_assert(ecs_vec_count(&null->last.particles) >= 1);
    const box_render_particle_pool_t *pool = ecs_vec_first_t(
        &null->last.particles, box_render_particle_pool_t);
    test_assert(pool->block.acceleration[3] > 0.0f);

    ecs_singleton_set(world, EffectClock, {.paused = true});
    ecs_progress(world, 0.1f);
    ecs_progress(world, 0.1f);
    box_render_sync(world);
    test_assert(ecs_vec_count(&null->last.particles) >= 1);
    pool = ecs_vec_first_t(&null->last.particles, box_render_particle_pool_t);
    test_flt(pool->block.acceleration[3], 0.0f);

    ecs_fini(world);
    box_render_null_free(null);
}

void EffectClock_paused_keeps_on_demand_surface(void) {
    // renderer/effects
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_singleton_set(world, Wind, {.direction = {1, 0}, .speed = 4});
    ecs_set(world, ecs_new(world), MeshShader, {.wind = true});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 5});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t pole = ecs_new(world);
    ecs_set(world, pole, Position, {0, 0, 0});
    ecs_set(world, pole, Box, {0.2f, 3, 0.2f});
    ecs_set(world, pole, WindSway, {.bend = 0.05f, .height = 3});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 64, .height = 64,
        .redraw = SurfaceRedrawOnChange});
    for (int32_t i = 0; i < 6; i ++) {
        ecs_progress(world, 0.1f);
    }

    int64_t drawn = ecs_get(world, surface, SurfaceRedrawStatus)->drawn;
    for (int32_t i = 0; i < 4; i ++) {
        ecs_progress(world, 0.1f);
    }

    test_int(ecs_get(world, surface, SurfaceRedrawStatus)->drawn, drawn + 4);
    ecs_singleton_set(world, EffectClock, {.paused = true});
    ecs_progress(world, 0.1f);
    ecs_progress(world, 0.1f);
    drawn = ecs_get(world, surface, SurfaceRedrawStatus)->drawn;
    for (int32_t i = 0; i < 4; i ++) {
        ecs_progress(world, 0.1f);
    }

    test_int(ecs_get(world, surface, SurfaceRedrawStatus)->drawn, drawn);

    ecs_fini(world);
    box_render_null_free(null);
}
