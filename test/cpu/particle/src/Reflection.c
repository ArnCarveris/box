/**
 * @file Reflection.c
 * @brief Tests for the registration of the particle components: the constructor values and the
 * values a script writes, in one world that imports only box.particle.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

void Reflection_defaults_and_script(void) {
    // particle/reflection
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxParticle);

    ecs_entity_t e = ecs_new(world);
    ecs_add(world, e, ParticleEmitter);
    ecs_add(world, e, ParticleCurves);
    ecs_add(world, e, ParticleAppearance);
    ecs_add(world, e, ParticleBurst);
    ecs_add(world, e, ParticleForces);
    ecs_add(world, e, ParticleCollision);
    ecs_add(world, e, ParticleLight);
    ecs_add(world, e, ParticleMotion);
    ecs_add(world, e, ParticleTimeline);
    ecs_add(world, e, ParticlePlayback);
    ecs_add(world, e, EffectFlash);

    const ParticleEmitter *p = ecs_get(world, e, ParticleEmitter);
    test_assert(p != NULL);
    test_int(p->max, 1000);
    test_flt(p->rate, 0);
    test_int(p->shape, EmitterPoint);
    test_flt(p->radius, 0);
    test_flt(p->extents[0], 0);
    test_flt(p->extents[1], 0);
    test_flt(p->extents[2], 0);
    test_uint(p->source, 0);
    test_flt(p->direction[0], 0);
    test_flt(p->direction[1], 1);
    test_flt(p->direction[2], 0);
    test_flt(p->spread, 0);
    test_flt(p->speed.min, 1);
    test_flt(p->speed.max, 1);
    test_flt(p->radial.min, 0);
    test_flt(p->radial.max, 0);
    test_flt(p->lifetime.min, 1);
    test_flt(p->lifetime.max, 2);
    test_flt(p->size.min, 0.1f);
    test_flt(p->size.max, 0.1f);
    test_flt(p->rotation.min, 0);
    test_flt(p->rotation.max, 0);
    test_flt(p->spin.min, 0);
    test_flt(p->spin.max, 0);
    test_flt(p->opacity.min, 1);
    test_flt(p->opacity.max, 1);
    test_flt(p->acceleration[0], 0);
    test_flt(p->acceleration[1], 0);
    test_flt(p->acceleration[2], 0);
    test_int(p->color.r, 255);
    test_int(p->color.g, 255);
    test_int(p->color.b, 255);
    test_flt(p->inherit_velocity, 0);
    test_int(p->color_variance.r, 0);
    test_int(p->color_variance.g, 0);
    test_int(p->color_variance.b, 0);
    test_uint(p->forces, 0);
    test_uint(p->seed, 0);
    test_bool(p->local, false);
    test_bool(p->linger, false);

    const ParticleCurves *c = ecs_get(world, e, ParticleCurves);
    test_assert(c != NULL);
    const ParticleCurve *empty[] = { &c->size, &c->opacity, &c->rotation, &c->spin };
    int32_t i;
    for (i = 0; i < 4; i ++) {
        test_int(empty[i]->kind, CurveLinear);
        test_int(ecs_vec_count(&empty[i]->keys), 0);
    }
    test_int(c->color.kind, CurveLinear);
    test_int(ecs_vec_count(&c->color.keys), 0);

    const ParticleAppearance *a = ecs_get(world, e, ParticleAppearance);
    test_assert(a != NULL);
    test_int(a->shape, ParticleCircle);
    test_int(a->blend, ParticleAlpha);
    test_uint(a->texture, 0);
    test_int(a->columns, 0);
    test_int(a->rows, 0);
    test_flt(a->fps, 0);
    test_flt(a->softness, 0);
    test_flt(a->stretch, 0);
    test_flt(a->lit, 0);

    const ParticleBurst *b = ecs_get(world, e, ParticleBurst);
    test_assert(b != NULL);
    test_int(b->count, 0);
    test_flt(b->at, 0);
    test_int(b->repeat, 0);

    const ParticleForces *f = ecs_get(world, e, ParticleForces);
    test_assert(f != NULL);
    test_flt(f->gravity[0], 0);
    test_flt(f->gravity[1], -9.81f);
    test_flt(f->gravity[2], 0);
    test_flt(f->wind[0], 0);
    test_flt(f->wind[1], 0);
    test_flt(f->wind[2], 0);
    test_flt(f->drift[0], 0);
    test_flt(f->drift[1], 0);
    test_flt(f->drift[2], 0);
    test_flt(f->drag, 0);
    test_flt(f->turbulence, 0);
    test_flt(f->turbulence_scale, 1);
    test_flt(f->global_wind, 0);
    test_assert(ecs_singleton_get(world, ParticleForces) == NULL);

    const ParticleCollision *col = ecs_get(world, e, ParticleCollision);
    test_assert(col != NULL);
    test_bool(col->ground, true);
    test_flt(col->height, 0);
    test_flt(col->bounce, 0.5f);
    test_flt(col->friction, 0.2f);
    test_bool(col->die, false);

    const ParticleLight *l = ecs_get(world, e, ParticleLight);
    test_assert(l != NULL);
    test_flt(l->intensity, 1);
    test_int(l->curve.kind, CurveLinear);
    test_int(ecs_vec_count(&l->curve.keys), 0);
    test_flt(l->period, 0);
    test_bool(l->loop, false);
    test_flt(l->fade, 0);

    const ParticleMotion *m = ecs_get(world, e, ParticleMotion);
    test_assert(m != NULL);
    const ParticleCurve *motion[] = {
        &m->velocity_x, &m->velocity_y, &m->velocity_z, &m->force_x, &m->force_y,
        &m->force_z, &m->speed, &m->drag
    };
    for (i = 0; i < 8; i ++) {
        test_int(motion[i]->kind, CurveLinear);
        test_int(ecs_vec_count(&motion[i]->keys), 0);
        test_int(ecs_vec_count(&motion[i]->max_keys), 0);
    }

    const ParticleTimeline *t = ecs_get(world, e, ParticleTimeline);
    test_assert(t != NULL);
    test_flt(t->period, 0);
    test_bool(t->loop, false);
    test_int(t->rate.kind, CurveLinear);
    test_int(ecs_vec_count(&t->rate.keys), 0);
    test_int(t->speed.kind, CurveLinear);
    test_int(ecs_vec_count(&t->speed.keys), 0);

    const ParticlePlayback *pb = ecs_get(world, e, ParticlePlayback);
    test_assert(pb != NULL);
    test_int(pb->state, ParticlePlaying);
    test_flt(pb->time, 0);
    test_bool(pb->reset, false);

    const EffectFlash *fl = ecs_get(world, e, EffectFlash);
    test_assert(fl != NULL);
    test_flt(fl->intensity, 0);
    test_flt(fl->seconds, 0);

    test_assert(ecs_script_run(world, "values",
        "using box.curve\n"
        "using box.particle\n"
        "smoke_tex {}\n"
        "leaf_tex {}\n"
        "plain {\n  Emitter: {}\n  Curves: {}\n  Motion: {}\n}\n"
        "stream { Emitter: {rate: 400} }\n"
        "custom { Emitter: {max: 20, rate: 5, shape: EmitterBox, radius: 2, "
        "extents: {1, 2, 3}, direction: {1, 0, 0}, spread: 30, speed: {2, 4}, radial: {1, 3}, "
        "lifetime: {3, 5}, size: {0.5, 1}, rotation: {10, 20}, spin: {-90, 90}, "
        "opacity: {0.25, 0.75}, acceleration: {0, -9.8, 0}, color: {10, 20, 30}, "
        "seed: 7, local: true, linger: true} }\n"
        "curves { Curves: {\n"
        "  size: {keys: [{0, 1}, {0.33333334, 2}, {0.6666667, 3}, {1, 4}]}\n"
        "  color: {keys: [{0, {255, 0, 0}}, {1, {0, 0, 255}}]}\n"
        "} }\n"
        "sprite { Appearance: {shape: Sprite, blend: Additive, "
        "texture: smoke_tex, columns: 4, rows: 2, fps: 12, softness: 0.5, stretch: 0.1, "
        "lit: 0.75} }\n"
        "leaves {\n"
        "  Appearance: {shape: Card, texture: leaf_tex}\n"
        "  Forces: {drag: 2, global_wind: 0.75, drift: {1, 2, 3}}\n"
        "}\n"
        "burst { Burst: {count: 40, at: 0.5, repeat: -1} }\n"
        "pulse { Timeline: {period: 2, loop: true, "
        "rate: {keys: [{0, 0}, {0.5, 1}, {1, 0}]}, "
        "speed: {kind: CurveCatmullRom, keys: [{0, 1}, {1, 2}]}} }\n"
        "light { Light: {intensity: 5, curve: {kind: CurveCatmullRom, keys: [{0, 0}, "
        "{0.33333334, 1}, {1, 0}]}, period: 2, loop: true, fade: 0.5} }\n"
        "motion { Motion: {\n"
        "  velocity_y: {kind: CurveCatmullRom, keys: [{0, 0}, {0.5, 0}, {1, 2}]}\n"
        "  force_x: {keys: [{0, 1}], max_keys: [{0, 3}]}\n"
        "} }\n", NULL) == 0);

    ecs_entity_t plain = ecs_lookup(world, "plain");
    test_int(ecs_get(world, plain, ParticleEmitter)->max, 1000);
    test_int(ecs_vec_count(&ecs_get(world, plain, ParticleCurves)->size.keys), 0);
    test_int(ecs_vec_count(&ecs_get(world, plain, ParticleMotion)->drag.keys), 0);

    p = ecs_get(world, ecs_lookup(world, "stream"), ParticleEmitter);
    test_assert(p != NULL);
    test_flt(p->rate, 400);
    test_int(p->max, 1000);
    test_flt(p->direction[1], 1);
    test_flt(p->speed.min, 1);
    test_flt(p->lifetime.max, 2);

    p = ecs_get(world, ecs_lookup(world, "custom"), ParticleEmitter);
    test_assert(p != NULL);
    test_int(p->max, 20);
    test_flt(p->rate, 5);
    test_int(p->shape, EmitterBox);
    test_flt(p->radius, 2);
    test_flt(p->extents[2], 3);
    test_flt(p->direction[0], 1);
    test_flt(p->direction[1], 0);
    test_flt(p->spread, 30);
    test_flt(p->speed.max, 4);
    test_flt(p->radial.min, 1);
    test_flt(p->radial.max, 3);
    test_flt(p->lifetime.min, 3);
    test_flt(p->size.min, 0.5f);
    test_flt(p->rotation.max, 20);
    test_flt(p->spin.min, -90);
    test_flt(p->opacity.max, 0.75f);
    test_flt(p->acceleration[1], -9.8f);
    test_int(p->color.g, 20);
    test_uint(p->seed, 7);
    test_bool(p->local, true);
    test_bool(p->linger, true);

    c = ecs_get(world, ecs_lookup(world, "curves"), ParticleCurves);
    test_assert(c != NULL);
    test_int(ecs_vec_count(&c->size.keys), 4);
    test_assert(ecs_vec_get_t(&c->size.keys, CurveKey, 1)->time == 1.0f / 3.0f);
    test_assert(ecs_vec_get_t(&c->size.keys, CurveKey, 2)->time == 2.0f / 3.0f);
    test_flt(ecs_vec_get_t(&c->size.keys, CurveKey, 3)->value, 4);
    test_int(ecs_vec_count(&c->opacity.keys), 0);
    test_int(ecs_vec_count(&c->color.keys), 2);
    const ParticleGradientKey *ck = ecs_vec_get_t(&c->color.keys, ParticleGradientKey, 1);
    test_flt(ck->time, 1);
    test_int(ck->color.r, 0);
    test_int(ck->color.b, 255);

    a = ecs_get(world, ecs_lookup(world, "sprite"), ParticleAppearance);
    test_assert(a != NULL);
    test_int(a->shape, ParticleSprite);
    test_int(a->blend, ParticleAdditive);
    test_uint(a->texture, ecs_lookup(world, "smoke_tex"));
    test_int(a->columns, 4);
    test_int(a->rows, 2);
    test_flt(a->fps, 12);
    test_flt(a->softness, 0.5f);
    test_flt(a->stretch, 0.1f);
    test_flt(a->lit, 0.75f);

    ecs_entity_t leaves = ecs_lookup(world, "leaves");
    a = ecs_get(world, leaves, ParticleAppearance);
    test_assert(a != NULL);
    test_int(a->shape, ParticleCard);
    test_uint(a->texture, ecs_lookup(world, "leaf_tex"));
    f = ecs_get(world, leaves, ParticleForces);
    test_assert(f != NULL);
    test_flt(f->global_wind, 0.75f);
    test_flt(f->drag, 2);
    test_flt(f->gravity[1], -9.81f);
    test_flt(f->drift[0], 1);
    test_flt(f->drift[1], 2);
    test_flt(f->drift[2], 3);

    b = ecs_get(world, ecs_lookup(world, "burst"), ParticleBurst);
    test_assert(b != NULL);
    test_int(b->count, 40);
    test_flt(b->at, 0.5f);
    test_int(b->repeat, -1);

    t = ecs_get(world, ecs_lookup(world, "pulse"), ParticleTimeline);
    test_assert(t != NULL);
    test_flt(t->period, 2);
    test_bool(t->loop, true);
    test_int(t->rate.kind, CurveLinear);
    test_int(ecs_vec_count(&t->rate.keys), 3);
    test_flt(ecs_vec_get_t(&t->rate.keys, CurveKey, 1)->time, 0.5f);
    test_flt(ecs_vec_get_t(&t->rate.keys, CurveKey, 1)->value, 1);
    test_int(t->speed.kind, CurveCatmullRom);
    test_flt(ecs_vec_get_t(&t->speed.keys, CurveKey, 1)->value, 2);

    l = ecs_get(world, ecs_lookup(world, "light"), ParticleLight);
    test_assert(l != NULL);
    test_flt(l->intensity, 5);
    test_int(l->curve.kind, CurveCatmullRom);
    test_int(ecs_vec_count(&l->curve.keys), 3);
    test_assert(ecs_vec_get_t(&l->curve.keys, CurveKey, 1)->time == 1.0f / 3.0f);
    test_flt(ecs_vec_get_t(&l->curve.keys, CurveKey, 1)->value, 1);
    test_flt(l->period, 2);
    test_bool(l->loop, true);
    test_flt(l->fade, 0.5f);

    m = ecs_get(world, ecs_lookup(world, "motion"), ParticleMotion);
    test_assert(m != NULL);
    test_int(m->velocity_y.kind, CurveCatmullRom);
    test_int(ecs_vec_count(&m->velocity_y.keys), 3);
    test_flt(ecs_vec_get_t(&m->velocity_y.keys, CurveKey, 2)->value, 2);
    test_int(ecs_vec_count(&m->force_x.max_keys), 1);
    test_flt(ecs_vec_first_t(&m->force_x.max_keys, CurveKey)->value, 3);
    test_int(ecs_vec_count(&m->speed.keys), 0);

    ecs_entity_t member = ecs_lookup_child(world, ecs_id(ParticleForces), "global_wind");
    test_assert(member != 0);
    const EcsMember *em = ecs_get(world, member, EcsMember);
    test_assert(em != NULL);
    test_uint(em->type, ecs_id(ecs_f32_t));
    test_int(em->offset, (int32_t)offsetof(ParticleForces, global_wind));

    ParticleShape shape = ParticleCard;
    char *str = ecs_ptr_to_expr(world, ecs_id(ParticleShape), &shape);
    test_assert(str != NULL);
    test_assert(strstr(str, "Card") != NULL);
    ecs_os_free(str);

    ecs_fini(world);
}
