/**
 * @file Ragdoll.c
 * @brief A limp Skin falls as bodies held by joints and gets up again.
 */

#include <box.h>
#include <bake_test.h>
#include "../../../../src/animation/skin_pose.h"
#include <math.h>

/* Frames per second the tests run at */
static const int32_t doll_rates[] = { 60, 15 };

static const char *DOLL_RIG =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.animation\n"
    "using box.physics\n"
    "shaders { opaque { box.material.MeshShader: {} }\n"
    "  skinned { box.material.MeshShader: {wind: true, surfaces: true, vertex_data: true} } }\n"
    "ground { Position: {0, 0.5, 0}; Box: {100, 1, 100}; RigidBody: {kind: Static} }\n"
    "prefab Rig {\n"
    "  hips { Position: {0, 0.9, 0}; Rotation: {0, 0, 0}; RigidBody: {}\n"
    "    { Position: {0, 0.2, 0}; Box: {0.3, 0.5, 0.2} }\n"
    "    leg { Position: {0, -0.1, 0}; Rotation: {0, 0, 0}\n"
    "      BallJoint: {swing: 1.2, twist: 0.4, friction: 1}\n"
    "      { Position: {0, -0.2, 0}; Box: {0.14, 0.36, 0.14} }\n"
    "      shin { Position: {0, -0.4, 0}; Rotation: {0, 0, 0}\n"
    "        Hinge: {lower: -2, upper: 0, friction: 1}\n"
    "        { Position: {0, -0.2, 0}; Box: {0.12, 0.38, 0.12} } } } } }\n"
    "bend { Clip: {duration: 1}\n"
    "  t { Track: {component: Rotation, member: \"x\", target: \"hips.leg.shin\",\n"
    "    curve: {keys: [{0, -0.5}, {1, -0.5}]}} } }\n"
    "doll { Position: {3, 1, 2}; Rotation: {0, 1, 0}\n"
    "  Skin: {rig: Rig, clips: [bend]}; Animator: {clip: bend}; Ragdoll: {rise: 0.5} }\n";

static void doll_run(
    ecs_world_t *world,
    int32_t rate,
    float seconds)
{
    int32_t frames = (int32_t)(seconds * (float)rate);
    for (int32_t i = 0; i < frames; i ++) {
        ecs_progress(world, 1.0f / (float)rate);
    }
}

static ecs_world_t* doll_world(
    ecs_entity_t *doll)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "doll", DOLL_RIG, NULL), 0);
    *doll = ecs_lookup(world, "doll");
    test_assert(*doll != 0);

    return world;
}

static void doll_limp(
    ecs_world_t *world,
    ecs_entity_t e,
    bool limp)
{
    Ragdoll *ragdoll = ecs_get_mut(world, e, Ragdoll);
    ragdoll->limp = limp;
    ecs_modified(world, e, Ragdoll);
}

static int32_t doll_hinges(
    ecs_world_t *world,
    ecs_entity_t *out)
{
    ecs_iter_t it = ecs_each(world, Hinge);
    int32_t count = 0;
    while (ecs_each_next(&it)) {
        for (int32_t i = 0; i < it.count; i ++) {
            if (!ecs_has_id(world, it.entities[i], EcsPrefab)) {
                *out = it.entities[i];
                count ++;
            }
        }
    }

    return count;
}

void Ragdoll_falls_and_gets_up(void) {
    for (int32_t i = 0; i < 2; i ++) {
        ecs_entity_t e, shin = 0;
        ecs_world_t *world = doll_world(&e);
        doll_run(world, doll_rates[i], 1);
        test_int(doll_hinges(world, &shin), 0);
        test_flt(ecs_get(world, e, Position)->y, 1);
        test_assert(!ecs_has(world, e, SkinPose));

        for (int32_t round = 0; round < 2; round ++) {
            doll_limp(world, e, true);
            doll_run(world, doll_rates[i], 4);
            test_int(doll_hinges(world, &shin), 1);
            test_assert(ecs_has(world, e, SkinPose));
            float knee = ecs_get(world, shin, Rotation)->x;
            test_assert(knee > -2.1f && knee < 0.1f);
            const Position *p = ecs_get(world, shin, Position);
            test_assert(fabs(p->x) < 0.03 && fabs(p->y + 0.4) < 0.03 && fabs(p->z) < 0.03);
            test_assert(ecs_get(world, e, Position)->y > 1.05);
            test_assert(ecs_get(world, e, Position)->y < 1.5);

            doll_limp(world, e, false);
            doll_run(world, doll_rates[i], 0.3f);
            test_int(doll_hinges(world, &shin), 0);
            test_assert(ecs_has(world, e, SkinPose));
            doll_run(world, doll_rates[i], 0.5f);
            test_assert(!ecs_has(world, e, SkinPose));
            test_assert(fabs(ecs_get(world, e, Position)->y - 1) < 0.02);
            test_assert(fabsf(ecs_get(world, e, Rotation)->x) < 0.001f);
            test_assert(fabsf(ecs_get(world, e, Rotation)->z) < 0.001f);
        }

        ecs_fini(world);
    }
}

void Ragdoll_keeps_pose_when_dropped(void) {
    ecs_entity_t e, shin = 0;
    ecs_world_t *world = doll_world(&e);
    doll_run(world, 60, 0.1f);
    ecs_set(world, e, Velocity, { 4, 0, 0 });
    double x = ecs_get(world, e, Position)->x;
    doll_limp(world, e, true);
    doll_run(world, 60, 0.02f);
    test_int(doll_hinges(world, &shin), 1);
    test_assert(fabsf(ecs_get(world, shin, Rotation)->x + 0.5f) < 0.1f);
    test_assert(fabs(ecs_get(world, e, Position)->y - 1.9) < 0.05);
    doll_run(world, 60, 0.3f);
    test_assert(ecs_get(world, e, Position)->x > x + 0.6);
    ecs_fini(world);
}

void Ragdoll_waits_for_ground(void) {
    ecs_entity_t e, shin = 0;
    ecs_world_t *world = doll_world(&e);
    ecs_set(world, e, Position, { 0, 20, 0 });
    doll_run(world, 60, 0.1f);
    doll_limp(world, e, true);
    doll_run(world, 60, 0.2f);
    doll_limp(world, e, false);
    doll_run(world, 60, 0.5f);
    test_int(doll_hinges(world, &shin), 1);
    doll_run(world, 60, 4);
    test_int(doll_hinges(world, &shin), 0);
    test_assert(fabs(ecs_get(world, e, Position)->y - 1) < 0.02);
    ecs_fini(world);
}

void Ragdoll_is_knocked_down(void) {
    for (int32_t i = 0; i < 4; i ++) {
        ecs_entity_t e, shin = 0;
        ecs_world_t *world = doll_world(&e);
        int32_t rate = doll_rates[i % 2];
        bool fast = i < 2;
        ecs_get_mut(world, e, Ragdoll)->hit = 3;
        ecs_entity_t ball = ecs_new(world);
        ecs_set(world, ball, Position, { 0, fast ? 2.2 : 1.3, 2 });
        ecs_set(world, ball, Sphere, { .radius = 0.3f });
        ecs_set(world, ball, RigidBody, { .velocity = { fast ? 15.0f : 2.0f, 0, 0 } });
        doll_run(world, rate, 0.5f);
        test_int(doll_hinges(world, &shin), fast);
        doll_run(world, rate, 1);
        test_int(doll_hinges(world, &shin), fast);
        test_assert(!fast || ecs_get(world, e, Position)->x > 3.5);
        test_bool(ecs_get(world, e, Ragdoll)->limp, false);
        ecs_delete(world, ball);

        doll_run(world, rate, 8);
        test_int(doll_hinges(world, &shin), 0);
        test_assert(!ecs_has(world, e, SkinPose));
        test_assert(fabs(ecs_get(world, e, Position)->y - 1) < 0.02);
        ecs_fini(world);
    }
}

void Ragdoll_leaves_nothing_behind(void) {
    for (int32_t i = 0; i < 2; i ++) {
        ecs_entity_t e, shin = 0;
        ecs_world_t *world = doll_world(&e);
        doll_run(world, 60, 0.1f);
        doll_limp(world, e, true);
        doll_run(world, 60, 0.5f);
        test_int(doll_hinges(world, &shin), 1);
        if (i) {
            ecs_delete(world, e);
        } else {
            ecs_remove(world, e, Ragdoll);
            doll_run(world, 60, 0.02f);
            test_assert(!ecs_has(world, e, SkinPose));
        }

        test_int(doll_hinges(world, &shin), 0);
        doll_run(world, 60, 0.2f);
        ecs_fini(world);
    }
}

void Ragdoll_packs_pose(void) {
    const float s = 0.70710678f;
    const float turns[][4] = {
        { 0, 0, 0, 1 }, { s, 0, 0, -s }, { 0.5f, -0.5f, 0.5f, 0.5f }, { -0.8f, 0.36f, 0, 0.48f }
    };
    const float shift[3] = { -1.25f, 0.001f, 7.5f };
    for (int32_t i = 0; i < 4; i ++) {
        float v[4], q[4], sum = 0, sign;
        box_skin_pose_pack(turns[i], shift, v);
        uint32_t low = (uint32_t)v[3], largest = low & 3;
        for (int32_t k = 0, at = 0; k < 4; k ++) {
            test_assert(v[k] >= 0 && v[k] < 16777216.0f && v[k] == floorf(v[k]));
            if (k != (int32_t)largest) {
                uint32_t x = (uint32_t)v[at];
                uint32_t part = (x >> 16) * 128 + ((low >> (2 + 7 * at)) & 127);
                q[k] = ((float)part / 32767.0f * 2 - 1) * s;
                sum += q[k] * q[k];
                test_assert(fabsf(((float)(x & 0xFFFF) / 65535.0f * 2 - 1) * 8 - shift[at]) <
                    0.0002f);
                at ++;
            }
        }

        q[largest] = sqrtf(1 - sum);
        sign = turns[i][largest] < 0 ? -1.0f : 1.0f;
        for (int32_t k = 0; k < 4; k ++) {
            test_assert(fabsf(q[k] - sign * turns[i][k]) < 0.0002f);
        }
    }
}
