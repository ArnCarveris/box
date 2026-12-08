/**
 * @file Skin.c
 * @brief Tests for the batches of Skin instances: their key, the palette of their pose in their
 * surface records and the uploads while their clips play.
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
#include "../animation/skin.h"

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
    "prefab Hero { Skin: {rig: Rig, clips: [wave, nod]}; Rgb: {255, 255, 255} }\n"
    "camera { Position: {0, 2, 10}; Camera: {fov: 60} }\n"
    "view { View: {camera: camera} }\n"
    "a : Hero { Position: {0, 0, 0}; Animator: {clip: wave} }\n"
    "b : Hero { Position: {5, 0, 0}; Animator: {clip: nod, time: 1, speed: 2, mode: PingPong} }\n"
    "d : Hero { Position: {0, 0, 5}; Animator: {clip: nod, time: 2, speed: 0} }\n"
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

void Skin_record_holds_palette(void) {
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

    const SkinPose *pa = ecs_get(world, a, SkinPose);
    const SkinPose *pb = ecs_get(world, b, SkinPose);
    test_assert(pa != NULL && pb != NULL);
    test_assert(!ecs_has(world, c, SkinPose));
    test_int((int)ra->p[1][0], pa->offset);
    test_int((int)ra->p[2][0], 2);
    test_int((int)rb->p[1][0], pb->offset);
    test_int((int)rb->p[2][0], 2);
    test_int((int)rc->p[2][0], -1);
    test_assert(pa->offset != pb->offset);

    ecs_fini(world);
}

void Skin_playing_uploads_palettes_only(void) {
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
    int32_t offset = ecs_get(world, a, SkinPose)->offset;
    float lift = 0.0f;
    for (i = 0; i < 16; i ++) {
        box_render_draws_stats_t stats;
        ecs_progress(world, 1.0f / 64.0f);
        box_render_sync(world);
        box_render_draws_stats(world, &stats);
        test_int(stats.upload_bytes, 0);
        test_int(stats.processed, 0);
        test_assert(ecs_vec_count(&null->last.skin_palettes) > offset + 4);
        const vec4 *palette = ecs_vec_get_t(&null->last.skin_palettes, vec4, offset);
        test_assert(palette[4][3] > lift);
        lift = palette[4][3];
    }

    sa = ecs_get(world, a, DrawSlot);
    test_assert(!memcmp(&before, box_draws_slot_surface(box_draws_batch(d, sa->batch),
        sa->slot), sizeof(before)));

    ecs_fini(world);
}

void Skin_still_pose_uploads_once(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    test_int(ecs_script_run(world, "skin", skin_scene, NULL), 0);
    ecs_set(world, ecs_lookup(world, "a"), Animator, {.clip = ecs_lookup(world, "wave")});
    ecs_set(world, ecs_lookup(world, "b"), Animator, {.clip = ecs_lookup(world, "nod")});
    int32_t i;
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 1.0f / 64.0f);
    }

    box_render_sync(world);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 1.0f / 64.0f);
        box_render_sync(world);
        test_int(ecs_vec_count(&null->last.skin_palettes), 0);
    }

    ecs_entity_t e = ecs_lookup(world, "d");
    Animator *animator = ecs_get_mut(world, e, Animator);
    animator->time = 3.0f;
    ecs_progress(world, 1.0f / 64.0f);
    box_render_sync(world);
    test_assert(ecs_vec_count(&null->last.skin_palettes) > 0);

    ecs_progress(world, 1.0f / 64.0f);
    box_render_sync(world);
    test_int(ecs_vec_count(&null->last.skin_palettes), 0);

    ecs_fini(world);
}

void Skin_animator_change_uploads_record(void) {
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
    ecs_entity_t c = ecs_lookup(world, "c");
    ecs_set(world, c, Animator, {.clip = ecs_lookup(world, "wave"), .speed = 1});
    box_render_draws_stats_t stats;
    ecs_progress(world, 1.0f / 64.0f);
    box_render_sync(world);
    box_render_draws_stats(world, &stats);
    test_assert(stats.surface_bytes > 0);
    test_int(stats.transform_bytes, 0);

    const SkinPose *p = ecs_get(world, c, SkinPose);
    test_assert(p != NULL && p->offset >= 0);
    const DrawSlot *sc = ecs_get(world, c, DrawSlot);
    const box_render_surface_t *rc = box_draws_slot_surface(box_draws_batch(d, sc->batch),
        sc->slot);
    test_int((int)rc->p[1][0], p->offset);
    test_int((int)rc->p[2][0], 2);

    ecs_remove(world, c, Animator);
    ecs_progress(world, 1.0f / 64.0f);
    box_render_sync(world);
    test_assert(!ecs_has(world, c, SkinPose));
    sc = ecs_get(world, c, DrawSlot);
    rc = box_draws_slot_surface(box_draws_batch(d, sc->batch), sc->slot);
    test_int((int)rc->p[2][0], -1);

    ecs_fini(world);
}

void Skin_pose_follows_game_clock(void) {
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
    ecs_entity_t a = ecs_lookup(world, "a");
    ecs_entity_t b = ecs_lookup(world, "b");
    ecs_add_id(world, b, UnscaledTime);
    ecs_singleton_set(world, GameClock, { .paused = true, .scale = 1 });
    ecs_progress(world, 1.0f / 64.0f);
    box_render_sync(world);

    int32_t count = 0;
    int32_t oa = ecs_get(world, a, SkinPose)->offset, ob = ecs_get(world, b, SkinPose)->offset;
    vec4 before_a, before_b;
    glm_vec4_copy(ECS_CONST_CAST(float*, box_skin_palettes(world, &count, NULL)[oa + 4]),
        before_a);
    glm_vec4_copy(ECS_CONST_CAST(float*, box_skin_palettes(world, &count, NULL)[ob + 3]),
        before_b);
    float time_a = ecs_get(world, a, Animator)->time;
    float time_b = ecs_get(world, b, Animator)->time;
    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 1.0f / 64.0f);
    }

    box_render_sync(world);
    test_flt(ecs_get(world, a, Animator)->time, time_a);
    test_assert(ecs_get(world, b, Animator)->time > time_b + 0.2f);
    const vec4 *palettes = box_skin_palettes(world, &count, NULL);
    test_assert(!memcmp(palettes[oa + 4], before_a, sizeof(vec4)));
    test_assert(memcmp(palettes[ob + 3], before_b, sizeof(vec4)));

    ecs_fini(world);
}
