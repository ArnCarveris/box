/**
 * @file Skin.c
 * @brief Tests for the batches of Skin instances: their key, the animation state and the fade
 * in their surface records and the uploads while their clips play.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <string.h>
#include "render.h"
#include "draw.h"
#include "draw_batch.h"
#include "draw_mover.h"
#include <box_render_null.h>
#include "stats.h"

static const char *skin_scene =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.material\n"
    "using box.animation\n"
    "using box.curve\n"
    "using box.camera\n"
    "using box.view\n"
    "shaders {\n"
    "  plain { MeshShader: {} }\n"
    "  skinned { MeshShader: {wind: true, surfaces: true, vertex_data: true} }\n"
    "}\n"
    "wave {\n"
    "  Clip: {duration: 2}\n"
    "  lift { Track: {component: Position, member: \"y\", target: \"arm\","
    "    curve: {keys: [{0, 1}, {2, 5}]}} }\n"
    "}\n"
    "nod {\n"
    "  Clip: {duration: 4}\n"
    "  turn { Track: {component: Rotation, member: \"y\", target: \"arm\","
    "    curve: {keys: [{0, 0}, {4, 1}]}} }\n"
    "}\n"
    "prefab Rig {\n"
    "  body { Position: {0, 0, 0}; Box: {1, 1, 1} }\n"
    "  arm { Position: {0, 1, 0}; Box: {1, 1, 1} }\n"
    "}\n"
    "prefab Hero { Skin: {rig: Rig, clips: [wave, nod], fade: 0.5}; Rgb: {255, 255, 255} }\n"
    "camera { Position: {0, 2, 10}; Camera: {fov: 60} }\n"
    "view { View: {camera: camera} }\n"
    "a : Hero { Position: {0, 0, 0}; Animator: {clip: wave} }\n"
    "b : Hero { Position: {5, 0, 0}; Animator: {clip: nod, time: 1, speed: 2, mode: PingPong} }\n"
    "c : Hero { Position: {-5, 0, 0} }\n"
    "plain { Position: {0, 0, -5}; Box: {1, 1, 1} }\n";

void Skin_batch_key(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    test_int(ecs_script_run(world, "skin", skin_scene, NULL), 0);
    ecs_progress(world, 1.0f / 64.0f);
    ecs_progress(world, 1.0f / 64.0f);
    box_render_sync(world);

    box_render_draws_t *d = box_draws_state(world);
    const DrawSlot *sa = ecs_get(world, ecs_lookup(world, "a"), DrawSlot);
    const DrawSlot *sb = ecs_get(world, ecs_lookup(world, "b"), DrawSlot);
    const DrawSlot *sc = ecs_get(world, ecs_lookup(world, "c"), DrawSlot);
    const DrawSlot *sp = ecs_get(world, ecs_lookup(world, "plain"), DrawSlot);
    test_assert(sa != NULL && sa->batch >= 0);
    test_assert(sb != NULL && sc != NULL && sp != NULL);
    test_int(sa->batch, sb->batch);
    test_int(sa->batch, sc->batch);
    test_assert(sa->batch != sp->batch);

    const box_draw_batch_t *batch = box_draws_batch(d, sa->batch);
    test_assert(batch->key.skin);
    test_assert(batch->key.surface);
    test_assert(!batch->key.wind);
    test_assert(!batch->key.dynamic_transform);
    test_assert(!box_draws_batch(d, sp->batch)->key.skin);

    int32_t i, found = 0;
    for (i = 0; i < ecs_vec_count(&null->last.batches); i ++) {
        const box_render_batch_t *draw = ecs_vec_get_t(&null->last.batches,
            box_render_batch_t, i);
        if (draw->mesh == batch->key.mesh) {
            test_assert(draw->wind);
            test_assert(draw->surface);
            test_assert(draw->wind_reach == 0.0f);
            found ++;
        } else if (draw->mesh == box_draws_batch(d, sp->batch)->key.mesh) {
            test_assert(!draw->wind);
        }
    }

    test_assert(found > 0);

    ecs_fini(world);
}

void Skin_record_holds_playback(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    test_int(ecs_script_run(world, "skin", skin_scene, NULL), 0);
    int32_t i;
    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 1.0f / 64.0f);
    }

    box_render_sync(world);
    box_render_draws_t *d = box_draws_state(world);
    ecs_entity_t a = ecs_lookup(world, "a");
    ecs_entity_t b = ecs_lookup(world, "b");
    ecs_entity_t c = ecs_lookup(world, "c");
    const DrawSlot *sa = ecs_get(world, a, DrawSlot);
    const DrawSlot *sb = ecs_get(world, b, DrawSlot);
    const DrawSlot *sc = ecs_get(world, c, DrawSlot);
    box_draw_batch_t *batch = box_draws_batch(d, sa->batch);
    const box_render_surface_t *ra = box_draws_slot_surface(batch, sa->slot);
    const box_render_surface_t *rb = box_draws_slot_surface(batch, sb->slot);
    const box_render_surface_t *rc = box_draws_slot_surface(batch, sc->slot);
    test_assert(ra != NULL && rb != NULL && rc != NULL);
    test_int((int)ra->p[0][0], BOX_SKIN_SURFACE);
    test_int((int)ra->p[2][0], 0);
    test_int((int)ra->p[2][1], AnimationLoop);
    test_int((int)rb->p[2][0], 1);
    test_int((int)rb->p[2][1], AnimationPingPong);
    test_int((int)rc->p[2][0], -1);
    test_assert(ra->p[1][1] == 1.0f);
    test_assert(rb->p[1][1] == 2.0f);

    float clock[2];
    box_render_skin_clock(ecs_singleton_get(world, GameTime)->time, clock);
    float since_a = (clock[0] - ra->p[1][2]) * 1024.0f + (clock[1] - ra->p[1][3]);
    float since_b = (clock[0] - rb->p[1][2]) * 1024.0f + (clock[1] - rb->p[1][3]);
    test_assert(since_a > 0.0f);
    test_assert(fabsf(ra->p[1][0] + ra->p[1][1] * since_a -
        ecs_get(world, a, Animator)->time) < 1e-4f);
    test_assert(fabsf(rb->p[1][0] + rb->p[1][1] * since_b -
        ecs_get(world, b, Animator)->time) < 1e-4f);

    ecs_fini(world);
}

void Skin_playing_uploads_nothing(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    test_int(ecs_script_run(world, "skin", skin_scene, NULL), 0);
    int32_t i;
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 1.0f / 64.0f);
    }

    box_render_sync(world);
    box_render_draws_t *d = box_draws_state(world);
    ecs_entity_t a = ecs_lookup(world, "a");
    const DrawSlot *sa = ecs_get(world, a, DrawSlot);
    box_render_surface_t before = *box_draws_slot_surface(box_draws_batch(d, sa->batch),
        sa->slot);
    float time = ecs_get(world, a, Animator)->time;
    for (i = 0; i < 16; i ++) {
        box_render_draws_stats_t stats;
        ecs_progress(world, 1.0f / 64.0f);
        box_render_sync(world);
        box_render_draws_stats(world, &stats);
        test_int(stats.upload_bytes, 0);
        test_int(stats.processed, 0);
    }

    test_assert(ecs_get(world, a, Animator)->time > time + 0.2f);
    sa = ecs_get(world, a, DrawSlot);
    test_assert(!memcmp(&before, box_draws_slot_surface(box_draws_batch(d, sa->batch),
        sa->slot), sizeof(before)));

    ecs_fini(world);
}

void Skin_seek_uploads_record(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    test_int(ecs_script_run(world, "skin", skin_scene, NULL), 0);
    int32_t i;
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 1.0f / 64.0f);
    }

    box_render_sync(world);
    box_render_draws_t *d = box_draws_state(world);
    ecs_entity_t a = ecs_lookup(world, "a");
    Animator *animator = ecs_get_mut(world, a, Animator);
    animator->time = 1.5f;
    box_render_draws_stats_t stats;
    ecs_progress(world, 1.0f / 64.0f);
    box_render_sync(world);
    box_render_draws_stats(world, &stats);
    test_assert(stats.surface_bytes > 0);
    test_int(stats.transform_bytes, 0);

    const DrawSlot *sa = ecs_get(world, a, DrawSlot);
    const box_render_surface_t *ra = box_draws_slot_surface(box_draws_batch(d, sa->batch),
        sa->slot);
    test_assert(fabsf(ra->p[1][0] - (1.5f + 1.0f / 64.0f)) < 1e-4f);

    ecs_progress(world, 1.0f / 64.0f);
    box_render_sync(world);
    box_render_draws_stats(world, &stats);
    test_int(stats.upload_bytes, 0);

    ecs_set(world, a, Animator, {.clip = ecs_lookup(world, "nod"), .speed = 1,
        .mode = AnimationLoop});
    ecs_progress(world, 1.0f / 64.0f);
    box_render_sync(world);
    box_render_draws_stats(world, &stats);
    test_assert(stats.surface_bytes > 0);
    sa = ecs_get(world, a, DrawSlot);
    ra = box_draws_slot_surface(box_draws_batch(d, sa->batch), sa->slot);
    test_int((int)ra->p[2][0], 1);

    ecs_remove(world, a, Animator);
    ecs_progress(world, 1.0f / 64.0f);
    box_render_sync(world);
    sa = ecs_get(world, a, DrawSlot);
    ra = box_draws_slot_surface(box_draws_batch(d, sa->batch), sa->slot);
    test_int((int)ra->p[2][0], -1);

    ecs_fini(world);
}

void Skin_record_follows_game_clock(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    test_int(ecs_script_run(world, "skin", skin_scene, NULL), 0);
    int32_t i;
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 1.0f / 64.0f);
    }

    box_render_sync(world);
    box_render_draws_t *d = box_draws_state(world);
    ecs_entity_t a = ecs_lookup(world, "a");
    ecs_entity_t b = ecs_lookup(world, "b");
    ecs_add_id(world, b, UnscaledTime);
    ecs_singleton_set(world, GameClock, { .paused = true, .scale = 1 });
    float time_a = ecs_get(world, a, Animator)->time;
    float time_b = ecs_get(world, b, Animator)->time;
    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 1.0f / 64.0f);
    }

    box_render_sync(world);
    test_flt(ecs_get(world, a, Animator)->time, time_a);
    test_assert(ecs_get(world, b, Animator)->time > time_b + 0.2f);

    const DrawSlot *sa = ecs_get(world, a, DrawSlot);
    const DrawSlot *sb = ecs_get(world, b, DrawSlot);
    box_draw_batch_t *batch = box_draws_batch(d, sa->batch);
    const box_render_surface_t *ra = box_draws_slot_surface(batch, sa->slot);
    const box_render_surface_t *rb = box_draws_slot_surface(batch, sb->slot);
    test_assert(ra->p[2][2] == 0.0f);
    test_assert(rb->p[2][2] == 1.0f);

    const box_render_material_clock_t *clock = &d->materials.clock;
    float game[2], real[2];
    box_render_skin_clock(ecs_singleton_get(world, GameTime)->time, game);
    box_render_skin_clock(ecs_get_world_info(world)->world_time_total, real);
    test_assert(clock->skin_clock[0] == game[0] && clock->skin_clock[1] == game[1]);
    test_assert(clock->skin_world_clock[0] == real[0] &&
        clock->skin_world_clock[1] == real[1]);
    test_assert(real[1] > game[1] + 0.1f);

    float since_a = (game[0] - ra->p[1][2]) * 1024.0f + (game[1] - ra->p[1][3]);
    float since_b = (real[0] - rb->p[1][2]) * 1024.0f + (real[1] - rb->p[1][3]);
    test_assert(fabsf(ra->p[1][0] + ra->p[1][1] * since_a - time_a) < 1e-4f);
    test_assert(fabsf(rb->p[1][0] + rb->p[1][1] * since_b -
        ecs_get(world, b, Animator)->time) < 1e-4f);

    ecs_fini(world);
}

void Skin_fade_record_holds_from_clip(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    test_int(ecs_script_run(world, "skin", skin_scene, NULL), 0);
    int32_t i;
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 1.0f / 64.0f);
    }

    box_render_sync(world);
    box_render_draws_t *d = box_draws_state(world);
    ecs_entity_t a = ecs_lookup(world, "a");
    const DrawSlot *sa = ecs_get(world, a, DrawSlot);
    const box_render_surface_t *ra = box_draws_slot_surface(box_draws_batch(d, sa->batch),
        sa->slot);
    test_assert(ra->p[2][3] == 0.0f);
    test_int((int)ra->p[3][0], -1);

    float time = ecs_get(world, a, Animator)->time;
    ecs_set(world, a, Animator, {.clip = ecs_lookup(world, "nod"), .speed = 1,
        .mode = AnimationLoop});
    ecs_progress(world, 1.0f / 64.0f);
    box_render_sync(world);
    float switched[2];
    box_render_skin_clock(ecs_singleton_get(world, GameTime)->time, switched);
    sa = ecs_get(world, a, DrawSlot);
    ra = box_draws_slot_surface(box_draws_batch(d, sa->batch), sa->slot);
    test_int((int)ra->p[2][0], 1);
    test_assert(ra->p[2][3] == 0.5f);
    test_int((int)ra->p[3][0], 0);
    test_flt(ra->p[3][1], time);
    test_assert(ra->p[3][2] == switched[0] && ra->p[3][3] == switched[1]);

    box_render_surface_t before = *ra;
    for (i = 0; i < 64; i ++) {
        box_render_draws_stats_t stats;
        ecs_progress(world, 1.0f / 64.0f);
        box_render_sync(world);
        box_render_draws_stats(world, &stats);
        test_int(stats.upload_bytes, 0);
    }

    sa = ecs_get(world, a, DrawSlot);
    test_assert(!memcmp(&before, box_draws_slot_surface(box_draws_batch(d, sa->batch),
        sa->slot), sizeof(before)));

    ecs_fini(world);
}

void Skin_clock_splits_time(void) {
    float clock[2];
    box_render_skin_clock(0.0, clock);
    test_assert(clock[0] == 0.0f && clock[1] == 0.0f);
    box_render_skin_clock(1023.5, clock);
    test_assert(clock[0] == 0.0f && clock[1] == 1023.5f);
    box_render_skin_clock(1024.0 * 7000.0 + 12.25, clock);
    test_assert(clock[0] == 7000.0f && clock[1] == 12.25f);
    box_render_skin_clock(-5.0, clock);
    test_assert(clock[0] == 0.0f && clock[1] == 0.0f);
}
