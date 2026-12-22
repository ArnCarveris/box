/**
 * @file Gradient.c
 * @brief Tests for the edits of gradients and curves of particle components that an editor makes:
 * the color of a gradient, inserting, moving and removing keys, the defaults of curves and the
 * script functions that read and edit the lists of keys of components.
 */

#include <box.h>
#include <bake_test.h>
#include <string.h>

/* The cases without a world call no flecs function that would set up the OS API they
 * allocate with. */
void Gradient_setup(void) {
    ecs_os_set_api_defaults();
}

void Gradient_color_without_keys(void) {
    ParticleGradient g = {0};
    rgb c = box_particle_gradient_color(&g, 0.5f);
    test_int(c.r, 255);
    test_int(c.g, 255);
    test_int(c.b, 255);
}

void Gradient_color_blends_linear(void) {
    ParticleGradient g = { CurveLinear, BOX_VEC_VIEW(ParticleGradientKey,
        {0, {255, 0, 0}}, {1, {0, 0, 255}}) };
    rgb a = box_particle_gradient_color(&g, 0);
    test_int(a.r, 255);
    test_int(a.b, 0);
    rgb b = box_particle_gradient_color(&g, 1);
    test_int(b.r, 0);
    test_int(b.b, 255);
    rgb m = box_particle_gradient_color(&g, 0.5f);
    int32_t expect = (int32_t)(box_linear_to_srgb(0.5f) * 255.0f + 0.5f);
    test_int(m.r, expect);
    test_int(m.g, 0);
    test_int(m.b, expect);
    rgb past = box_particle_gradient_color(&g, 2);
    test_int(past.b, 255);
}

void Gradient_color_bad_is_white(void) {
    ParticleGradient g = { CurveLinear, BOX_VEC_VIEW(ParticleGradientKey,
        {0, {255, 0, 0}}, {0, {0, 0, 255}}) };
    rgb c = box_particle_gradient_color(&g, 0.5f);
    test_int(c.r, 255);
    test_int(c.g, 255);
    test_int(c.b, 255);
}

void Gradient_insert_keeps_color(void) {
    ParticleGradient g = { CurveLinear };
    ecs_vec_init_t(NULL, &g.keys, ParticleGradientKey, 0);
    *ecs_vec_append_t(NULL, &g.keys, ParticleGradientKey) = (ParticleGradientKey){0, {255, 0, 0}};
    *ecs_vec_append_t(NULL, &g.keys, ParticleGradientKey) = (ParticleGradientKey){1, {0, 0, 255}};
    rgb before = box_particle_gradient_color(&g, 0.25f);

    test_int(box_particle_gradient_insert(&g, 0.25f), 1);
    test_int(ecs_vec_count(&g.keys), 3);
    const ParticleGradientKey *k = ecs_vec_first_t(&g.keys, ParticleGradientKey);
    test_flt(k[1].time, 0.25f);
    test_int(k[1].color.r, before.r);
    test_int(k[1].color.g, before.g);
    test_int(k[1].color.b, before.b);
    test_flt(k[2].time, 1);

    test_int(box_particle_gradient_insert(&g, 0.2505f), 1);
    test_int(ecs_vec_count(&g.keys), 3);
    test_int(box_particle_gradient_insert(&g, NAN), -1);
    test_int(box_particle_gradient_insert(&g, 1.5f), 3);
    k = ecs_vec_first_t(&g.keys, ParticleGradientKey);
    test_int(k[3].color.b, 255);

    ecs_vec_fini_t(NULL, &g.keys, ParticleGradientKey);
}

void Gradient_insert_into_empty_is_white(void) {
    ParticleGradient g = { CurveLinear };
    ecs_vec_init_t(NULL, &g.keys, ParticleGradientKey, 0);
    test_int(box_particle_gradient_insert(&g, 0.5f), 0);
    const ParticleGradientKey *k = ecs_vec_first_t(&g.keys, ParticleGradientKey);
    test_int(k[0].color.r, 255);
    test_int(k[0].color.g, 255);
    test_int(k[0].color.b, 255);
    ecs_vec_fini_t(NULL, &g.keys, ParticleGradientKey);
}

void Gradient_move_and_erase(void) {
    ParticleGradient g = { CurveLinear };
    ecs_vec_init_t(NULL, &g.keys, ParticleGradientKey, 0);
    *ecs_vec_append_t(NULL, &g.keys, ParticleGradientKey) = (ParticleGradientKey){0, {1, 2, 3}};
    *ecs_vec_append_t(NULL, &g.keys, ParticleGradientKey) = (ParticleGradientKey){0.5f, {4, 5, 6}};
    *ecs_vec_append_t(NULL, &g.keys, ParticleGradientKey) = (ParticleGradientKey){1, {7, 8, 9}};

    box_particle_gradient_move(&g, 1, 0.75f);
    const ParticleGradientKey *k = ecs_vec_first_t(&g.keys, ParticleGradientKey);
    test_flt(k[1].time, 0.75f);
    test_int(k[1].color.g, 5);
    box_particle_gradient_move(&g, 1, 2);
    test_flt(k[1].time, 1 - BOX_CURVE_KEY_GAP);
    box_particle_gradient_move(&g, 7, 0.5f);
    box_particle_gradient_move(&g, 1, NAN);
    test_flt(k[1].time, 1 - BOX_CURVE_KEY_GAP);

    box_particle_gradient_erase(&g, 0);
    test_int(ecs_vec_count(&g.keys), 2);
    k = ecs_vec_first_t(&g.keys, ParticleGradientKey);
    test_int(k[0].color.g, 5);
    test_int(k[1].color.g, 8);
    box_particle_gradient_erase(&g, 2);
    test_int(ecs_vec_count(&g.keys), 2);

    ecs_vec_fini_t(NULL, &g.keys, ParticleGradientKey);
}

void Gradient_curve_defaults(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxParticle);
    test_flt(box_particle_curve_default(ecs_id(ParticleCurves), "size"), 1);
    test_flt(box_particle_curve_default(ecs_id(ParticleCurves), "opacity"), 1);
    test_flt(box_particle_curve_default(ecs_id(ParticleCurves), "rotation"), 0);
    test_flt(box_particle_curve_default(ecs_id(ParticleCurves), "spin"), 1);
    test_flt(box_particle_curve_default(ecs_id(ParticleMotion), "velocity_y"), 0);
    test_flt(box_particle_curve_default(ecs_id(ParticleMotion), "force_z"), 0);
    test_flt(box_particle_curve_default(ecs_id(ParticleMotion), "speed"), 1);
    test_flt(box_particle_curve_default(ecs_id(ParticleMotion), "drag"), 1);
    test_flt(box_particle_curve_default(ecs_id(ParticleTimeline), "rate"), 1);
    test_flt(box_particle_curve_default(ecs_id(ParticleLight), "curve"), 1);
    test_flt(box_particle_curve_default(ecs_id(ParticleEmitter), "rate"), 0);

    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world,
        "box.particle.curve_default(box.particle.Curves, \"opacity\") == 1 && "
        "box.particle.curve_default(box.particle.Curves, \"rotation\") == 0 && "
        "box.particle.curve_default(box.particle.Curves, \"color\") == 0 && "
        "box.particle.curve_default(box.particle.Emitter, \"rate\") == 0 && "
        "box.particle.curve_default(box.particle.Timeline, \"speed\") == 1", &v, NULL) != NULL);
    test_bool(*(bool*)v.ptr, true);
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_fini(world);
}

void Gradient_script_reads_keys_and_samples(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxParticle);
    test_int(ecs_script_run(world, "fx",
        "using box.particle\n"
        "e {\n"
        "  Curves: {\n"
        "    size: {keys: [{0, 0.5}, {1, 2}], max_keys: [{0, 1}]}\n"
        "    color: {keys: [{0, {255, 0, 0}}, {1, {0, 0, 255}}]}\n"
        "  }\n"
        "}\n", NULL), 0);

    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world,
        "box.particle.gradient_keys(e, box.particle.Curves, \"color\", \"keys\").count() == 2 && "
        "box.particle.gradient_keys(e, box.particle.Curves, \"color\", \"keys\")[1].color.b "
        "== 255 && "
        "box.particle.gradient_keys(e, box.particle.Curves, \"color\", \"max_keys\").count() "
        "== 0 && "
        "box.particle.gradient_keys(e, box.particle.Curves, \"size\", \"keys\").count() == 0 && "
        "box.curve.keys(e, box.particle.Curves, \"size\", \"keys\").count() == 2 && "
        "box.curve.keys(e, box.particle.Curves, \"size\", \"max_keys\").count() == 1 && "
        "box.curve.keys(e, box.particle.Curves, \"color\", \"keys\").count() == 0",
        &v, NULL) != NULL);
    test_bool(*(bool*)v.ptr, true);
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_value_t s = {0};
    test_assert(ecs_expr_run(world,
        "box.particle.gradient_samples(e, box.particle.Curves, \"color\", \"keys\", 3)",
        &s, NULL) != NULL);
    const ecs_vec_t *samples = s.ptr;
    test_int(ecs_vec_count(samples), 3);
    const rgb *c = ecs_vec_first_t(samples, rgb);
    test_int(c[0].r, 255);
    test_int(c[2].b, 255);
    rgb mid = box_particle_gradient_color(&ecs_get(world, ecs_lookup(world, "e"),
        ParticleCurves)->color, 0.5f);
    test_int(c[1].r, mid.r);
    test_int(c[1].b, mid.b);
    ecs_ptr_free(world, s.type, s.ptr);

    s = (ecs_value_t){0};
    test_assert(ecs_expr_run(world,
        "box.particle.gradient_samples(e, box.particle.Curves, \"color\", \"max_keys\", 2)",
        &s, NULL) != NULL);
    samples = s.ptr;
    test_int(ecs_vec_count(samples), 2);
    test_int(ecs_vec_first_t(samples, rgb)[0].g, 255);
    ecs_ptr_free(world, s.type, s.ptr);

    ecs_fini(world);
}

void Gradient_script_edits_return_text(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxParticle);
    test_int(ecs_script_run(world, "fx",
        "using box.particle\n"
        "e {\n"
        "  Curves: {color: {keys: [{0, {255, 0, 0}}, {1, {0, 0, 255}}]}}\n"
        "}\n", NULL), 0);
    ecs_entity_t e = ecs_lookup(world, "e");

    const char *exprs[] = {
        "box.particle.gradient_insert(e, box.particle.Curves, \"color\", \"keys\", 0.5)",
        "box.particle.gradient_move(e, box.particle.Curves, \"color\", \"keys\", 0, 0.25)",
        "box.particle.gradient_erase(e, box.particle.Curves, \"color\", \"keys\", 1)",
        "box.particle.gradient_insert(e, box.particle.Curves, \"size\", \"keys\", 0.5)"
    };
    const int32_t counts[] = {3, 2, 1, -1};

    for (int32_t i = 0; i < 4; i ++) {
        ecs_value_t v = {0};
        test_assert(ecs_expr_run(world, exprs[i], &v, NULL) != NULL);
        const char *text = *(char**)v.ptr;
        if (counts[i] < 0) {
            test_str(text, "");
        } else {
            char *expr = flecs_asprintf("{keys: %s}", text);
            ParticleGradient parsed = {0};
            test_assert(ecs_expr_run(world, expr, &(ecs_value_t){
                .type = ecs_id(ParticleGradient), .ptr = &parsed }, NULL) != NULL);
            test_int(ecs_vec_count(&parsed.keys), counts[i]);
            const ParticleGradientKey *k = ecs_vec_first_t(&parsed.keys, ParticleGradientKey);
            if (i == 0) {
                test_flt(k[1].time, 0.5f);
                test_assert(k[1].color.r > 0 && k[1].color.b > 0);
            } else if (i == 1) {
                test_flt(k[0].time, 0.25f);
            } else {
                test_int(k[0].color.r, 255);
            }

            ecs_vec_fini_t(NULL, &parsed.keys, ParticleGradientKey);
            ecs_vec_fini_t(NULL, &parsed.max_keys, ParticleGradientKey);
            ecs_os_free(expr);
        }

        ecs_ptr_free(world, v.type, v.ptr);
    }

    test_int(ecs_vec_count(&ecs_get(world, e, ParticleCurves)->color.keys), 2);

    ecs_fini(world);
}
