/**
 * @file Footprint.c
 * @brief Tests for the shapes the engine writes into a TexFootprint with a filter: outlines,
 * heights and contact of the shape entities of tagged objects, kept as they move and change.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>

void Footprint_box_object(void) {
    // textures/graph
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t tag = ecs_new(world);
    ecs_entity_t root = ecs_new(world);
    ecs_set(world, root, Position, {10, 0, 20});
    ecs_set(world, root, Rotation, {0, (float)GLM_PI_2, 0});
    ecs_add_id(world, root, tag);
    ecs_entity_t wall = ecs_new_w_pair(world, EcsChildOf, root);
    ecs_set(world, wall, Position, {0, 1.5, 0});
    ecs_set(world, wall, Box, {4, 3, 6});
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, TexFootprint, {.filter = tag, .slice = 1, .min_size = 0.5f});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    const TexFootprint *f = ecs_get(world, fp, TexFootprint);
    test_int(ecs_vec_count(&f->shapes), 1);
    const TexFootprintShape *s = ecs_vec_first(&f->shapes);
    test_assert(f->x == 10 && f->z == 20);
    test_assert(fabsf(s->center[0]) < 1e-4f && fabsf(s->center[1]) < 1e-4f);
    test_int(s->kind, FootprintBox);
    test_int(s->profile, FootprintFlat);
    test_assert(fabsf(s->half[0] - 2) < 1e-4f && fabsf(s->half[1] - 3) < 1e-4f);
    test_assert(fabsf(fabsf(s->angle) - 90) < 1e-3f);
    test_assert(fabsf(s->height - 3) < 1e-4f);
    test_assert(fabsf(s->base) < 1e-4f);
    test_bool(s->contact, true);

    ecs_fini(world);
}

void Footprint_round_shapes(void) {
    // textures/graph
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t tag = ecs_new(world);
    ecs_entity_t silo = ecs_new(world);
    ecs_set(world, silo, Position, {0, 2, 0});
    ecs_set(world, silo, Cylinder, {.segments = 24, .length = 4, .radius = 2});
    ecs_add_id(world, silo, tag);
    ecs_entity_t dome = ecs_new(world);
    ecs_set(world, dome, Position, {20, 3, 0});
    ecs_set(world, dome, Sphere, {.segments = 24, .radius = 3});
    ecs_add_id(world, dome, tag);
    ecs_entity_t cone = ecs_new(world);
    ecs_set(world, cone, Position, {-20, 5, 0});
    ecs_set(world, cone, Frustum, {.segments = 24, .length = 2, .radius_bottom = 4,
        .radius_top = 1});
    ecs_add_id(world, cone, tag);
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, TexFootprint, {.filter = tag, .slice = 1, .min_size = 0.5f});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    const TexFootprint *f = ecs_get(world, fp, TexFootprint);
    test_int(ecs_vec_count(&f->shapes), 3);
    const TexFootprintShape *s = ecs_vec_first(&f->shapes);
    int32_t i, found = 0;
    for (i = 0; i < 3; i ++) {
        double x = f->x + (double)s[i].center[0];
        test_int(s[i].kind, FootprintEllipse);
        test_bool(s[i].contact, true);
        if (fabs(x) < 1e-3) {
            test_int(s[i].profile, FootprintFlat);
            test_assert(fabsf(s[i].half[0] - 2) < 1e-3f && fabsf(s[i].half[1] - 2) < 1e-3f);
            test_assert(fabsf(s[i].height - 4) < 1e-3f && fabsf(s[i].base) < 1e-3f);
            found |= 1;
        } else if (fabs(x - 20) < 1e-3) {
            test_int(s[i].profile, FootprintDome);
            test_assert(fabsf(s[i].half[0] - 3) < 0.1f);
            test_assert(fabsf(s[i].height - 6) < 0.1f && fabsf(s[i].rim - 3) < 0.1f);
            test_assert(fabsf(s[i].base) < 0.1f);
            found |= 2;
        } else if (fabs(x + 20) < 1e-3) {
            test_int(s[i].profile, FootprintCone);
            test_assert(fabsf(s[i].half[0] - 4) < 1e-3f);
            test_assert(fabsf(s[i].plateau - 0.25f) < 1e-3f);
            test_assert(fabsf(s[i].height - 2) < 1e-3f && fabsf(s[i].rim) < 1e-3f);
            test_assert(fabsf(s[i].base - 4) < 1e-3f);
            found |= 4;
        }
    }

    test_int(found, 7);

    ecs_fini(world);
}

void Footprint_lying_cylinder(void) {
    // textures/graph
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t tag = ecs_new(world);
    ecs_entity_t pipe = ecs_new(world);
    ecs_set(world, pipe, Position, {0, 1, 0});
    ecs_set(world, pipe, Rotation, {(float)GLM_PI_2, 0, 0});
    ecs_set(world, pipe, Cylinder, {.segments = 24, .length = 8, .radius = 1});
    ecs_add_id(world, pipe, tag);
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, TexFootprint, {.filter = tag, .slice = 1, .min_size = 0.5f});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    const TexFootprint *f = ecs_get(world, fp, TexFootprint);
    test_int(ecs_vec_count(&f->shapes), 1);
    const TexFootprintShape *s = ecs_vec_first(&f->shapes);
    test_int(s->kind, FootprintBox);
    test_assert(fabsf(fabsf(s->angle)) < 1e-3f || fabsf(fabsf(s->angle) - 180) < 1e-3f);
    test_assert(fabsf(s->half[0] - 1) < 0.01f && fabsf(s->half[1] - 4) < 0.01f);
    test_assert(fabsf(s->height - 2) < 0.01f);
    test_assert(fabsf(s->base) < 0.01f);

    ecs_fini(world);
}

void Footprint_slice_contact(void) {
    // textures/graph
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t tag = ecs_new(world);
    ecs_entity_t root = ecs_new(world);
    ecs_set(world, root, Position, {0, 2, 0});
    ecs_add_id(world, root, tag);
    ecs_entity_t base = ecs_new_w_pair(world, EcsChildOf, root);
    ecs_set(world, base, Position, {0, 1, 0});
    ecs_set(world, base, Box, {6, 2, 6});
    ecs_entity_t deck = ecs_new_w_pair(world, EcsChildOf, root);
    ecs_set(world, deck, Position, {5, 5.5, 0});
    ecs_set(world, deck, Box, {4, 1, 4});
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, TexFootprint, {.filter = tag, .slice = 1, .min_size = 0.5f});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    const TexFootprint *f = ecs_get(world, fp, TexFootprint);
    test_int(ecs_vec_count(&f->shapes), 2);
    const TexFootprintShape *s = ecs_vec_first(&f->shapes);
    const TexFootprintShape *b = s[0].half[0] > s[1].half[0] ? &s[0] : &s[1];
    const TexFootprintShape *d = b == &s[0] ? &s[1] : &s[0];
    test_bool(b->contact, true);
    test_bool(d->contact, false);
    test_assert(fabsf(b->base - 2) < 1e-4f && fabsf(d->base - 2) < 1e-4f);
    test_assert(fabsf(b->height - 2) < 1e-4f);
    test_assert(fabsf(d->height - 6) < 1e-4f);

    ecs_fini(world);
}

void Footprint_min_size(void) {
    // textures/graph
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t tag = ecs_new(world);
    ecs_entity_t post = ecs_new(world);
    ecs_set(world, post, Position, {0, 1, 0});
    ecs_set(world, post, Box, {0.2f, 2, 0.2f});
    ecs_add_id(world, post, tag);
    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, {5, 1, 0});
    ecs_set(world, wall, Box, {0.2f, 2, 10});
    ecs_add_id(world, wall, tag);
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, TexFootprint, {.filter = tag, .slice = 1, .min_size = 0.5f});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    const TexFootprint *f = ecs_get(world, fp, TexFootprint);
    test_int(ecs_vec_count(&f->shapes), 1);
    const TexFootprintShape *s = ecs_vec_first(&f->shapes);
    test_assert(fabs(f->x + (double)s->center[0] - 5) < 1e-4);

    ecs_fini(world);
}

void Footprint_untagged_ignored(void) {
    // textures/graph
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t tag = ecs_new(world);
    ecs_entity_t rock = ecs_new(world);
    ecs_set(world, rock, Position, {0, 1, 0});
    ecs_set(world, rock, Box, {2, 2, 2});
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, TexFootprint, {.filter = tag, .slice = 1, .min_size = 0.5f});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 0);

    ecs_add_id(world, rock, tag);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 1);

    ecs_remove_id(world, rock, tag);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 0);

    ecs_fini(world);
}

void Footprint_moves_and_deletes(void) {
    // textures/graph
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t tag = ecs_new(world);
    ecs_entity_t root = ecs_new(world);
    ecs_set(world, root, Position, {0, 0, 0});
    ecs_add_id(world, root, tag);
    ecs_entity_t hut = ecs_new_w_pair(world, EcsChildOf, root);
    ecs_set(world, hut, Position, {0, 1, 0});
    ecs_set(world, hut, Box, {4, 2, 4});
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, TexFootprint, {.filter = tag, .slice = 1, .min_size = 0.5f});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_assert(ecs_get(world, fp, TexFootprint)->x == 0);

    ecs_set(world, root, Position, {30, 2, -12});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    const TexFootprint *f = ecs_get(world, fp, TexFootprint);
    test_int(ecs_vec_count(&f->shapes), 1);
    test_assert(f->x == 30 && f->z == -12);
    test_assert(fabsf(((const TexFootprintShape*)ecs_vec_first(&f->shapes))->base - 2) < 1e-4f);

    ecs_delete(world, root);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 0);

    ecs_fini(world);
}

void Footprint_without_filter(void) {
    // textures/graph
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t fp = ecs_new(world);
    TexFootprint *f = ecs_ensure(world, fp, TexFootprint);
    TexFootprintShape *s = ecs_vec_append_t(NULL, &f->shapes, TexFootprintShape);
    *s = (TexFootprintShape){.half = {3, 3}, .height = 2, .contact = true};
    ecs_modified(world, fp, TexFootprint);
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    f = ecs_ensure(world, fp, TexFootprint);
    test_int(ecs_vec_count(&f->shapes), 1);
    test_flt(((TexFootprintShape*)ecs_vec_first(&f->shapes))->height, 2);
    test_flt(f->slice, 1);
    test_flt(f->min_size, 0.5f);

    ecs_fini(world);
}

void Footprint_ground_cut(void) {
    // textures/graph
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t tag = ecs_new(world);
    ecs_entity_t dome = ecs_new(world);
    ecs_set(world, dome, Position, {0, 0, 0});
    ecs_add_id(world, dome, tag);
    ecs_entity_t cap = ecs_new_w_pair(world, EcsChildOf, dome);
    ecs_set(world, cap, Position, {0, -5, 0});
    ecs_set(world, cap, Sphere, {.segments = 32, .radius = 10});
    ecs_entity_t lock = ecs_new_w_pair(world, EcsChildOf, dome);
    ecs_set(world, lock, Position, {12, 1.5, 0});
    ecs_set(world, lock, Box, {3, 3, 3});
    ecs_entity_t buried = ecs_new_w_pair(world, EcsChildOf, dome);
    ecs_set(world, buried, Position, {0, -12, 0});
    ecs_set(world, buried, Box, {30, 2, 30});
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, TexFootprint, {.filter = tag, .slice = 1, .min_size = 0.5f});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    const TexFootprint *f = ecs_get(world, fp, TexFootprint);
    test_int(ecs_vec_count(&f->shapes), 3);
    const TexFootprintShape *s = ecs_vec_first(&f->shapes);
    int32_t i;
    for (i = 0; i < 3; i ++) {
        test_assert(fabsf(s[i].base + 15) < 0.1f);
        if (s[i].kind == FootprintBox && s[i].half[0] < 2) {
            test_bool(s[i].contact, false);
        }
    }

    ecs_set(world, fp, TexFootprint, {.filter = tag, .slice = 1, .min_size = 0.5f,
        .cut = true, .ground = 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    f = ecs_get(world, fp, TexFootprint);
    test_int(ecs_vec_count(&f->shapes), 2);
    s = ecs_vec_first(&f->shapes);
    int32_t found = 0;
    for (i = 0; i < 2; i ++) {
        double x = f->x + (double)s[i].center[0];
        test_assert(fabsf(s[i].base) < 1e-3f);
        test_bool(s[i].contact, true);
        if (fabs(x) < 1e-3) {
            test_int(s[i].kind, FootprintEllipse);
            test_int(s[i].profile, FootprintDome);
            test_assert(fabsf(s[i].half[0] - sqrtf(75)) < 0.15f);
            test_assert(fabsf(s[i].height - 5) < 0.1f);
            test_assert(fabsf(s[i].rim) < 1e-3f);
            found |= 1;
        } else if (fabs(x - 12) < 1e-3) {
            test_int(s[i].kind, FootprintBox);
            test_assert(fabsf(s[i].height - 3) < 1e-3f);
            found |= 2;
        }
    }

    test_int(found, 3);

    ecs_fini(world);
}

void Footprint_ground_cut_cone(void) {
    // textures/graph
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t tag = ecs_new(world);
    ecs_entity_t spire = ecs_new(world);
    ecs_set(world, spire, Position, {0, 0, 0});
    ecs_set(world, spire, Frustum, {.segments = 24, .length = 8, .radius_bottom = 4,
        .radius_top = 0});
    ecs_add_id(world, spire, tag);
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, TexFootprint, {.filter = tag, .slice = 1, .min_size = 0.5f,
        .cut = true, .ground = 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    const TexFootprint *f = ecs_get(world, fp, TexFootprint);
    test_int(ecs_vec_count(&f->shapes), 1);
    const TexFootprintShape *s = ecs_vec_first(&f->shapes);
    test_int(s->profile, FootprintCone);
    test_assert(fabsf(s->half[0] - 2) < 1e-3f && fabsf(s->half[1] - 2) < 1e-3f);
    test_assert(fabsf(s->height - 4) < 1e-3f);
    test_assert(fabsf(s->rim) < 1e-3f && fabsf(s->base) < 1e-3f);

    ecs_fini(world);
}

void Footprint_range_keeps_all(void) {
    // textures/graph
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t tag = ecs_new(world);
    int32_t i, count = BOX_TEX_FOOTPRINT_SHAPES + 72;
    for (i = 0; i < count; i ++) {
        ecs_entity_t crate = ecs_new(world);
        ecs_set(world, crate, Position, {(float)(i % 20) * 10, 1, (float)(i / 20) * 10});
        ecs_set(world, crate, Box, {2 + (float)i * 0.01f, 2, 2});
        ecs_add_id(world, crate, tag);
    }

    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, TexFootprint, {.filter = tag, .slice = 1, .min_size = 0.5f, .range = 16});
    ecs_entity_t capped = ecs_new(world);
    ecs_set(world, capped, TexFootprint, {.filter = tag, .slice = 1, .min_size = 0.5f});
    ecs_log_set_level(-4);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_log_set_level(-1);

    const TexFootprint *f = ecs_get(world, fp, TexFootprint);
    test_int(ecs_vec_count(&f->shapes), count);
    const TexFootprintShape *s = ecs_vec_first(&f->shapes);
    test_assert(s[0].half[0] > s[count - 1].half[0]);
    test_int(ecs_vec_count(&ecs_get(world, capped, TexFootprint)->shapes),
        BOX_TEX_FOOTPRINT_SHAPES);

    ecs_fini(world);
}

void Footprint_dynamic_ignored(void) {
    // textures/graph
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t tag = ecs_new(world);
    ecs_entity_t root = ecs_new(world);
    ecs_set(world, root, Position, {0, 0, 0});
    ecs_add_id(world, root, tag);
    ecs_entity_t hut = ecs_new_w_pair(world, EcsChildOf, root);
    ecs_set(world, hut, Position, {0, 1, 0});
    ecs_set(world, hut, Box, {4, 2, 4});
    ecs_entity_t arm = ecs_new_w_pair(world, EcsChildOf, root);
    ecs_set(world, arm, Position, {0, 10, 0});
    ecs_add_id(world, arm, DynamicTransform);
    ecs_entity_t boom = ecs_new_w_pair(world, EcsChildOf, arm);
    ecs_set(world, boom, Position, {6, 0, 0});
    ecs_set(world, boom, Box, {12, 1, 1});
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, TexFootprint, {.filter = tag, .slice = 1, .min_size = 0.5f});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    const TexFootprint *f = ecs_get(world, fp, TexFootprint);
    test_int(ecs_vec_count(&f->shapes), 1);
    const TexFootprintShape *s = ecs_vec_first(&f->shapes);
    test_assert(fabsf(s->height - 2) < 1e-4f);

    ecs_set(world, arm, Rotation, {0, 1, 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 1);

    ecs_fini(world);
}

void Footprint_shape_added_removed(void) {
    // textures/graph
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t tag = ecs_new(world);
    ecs_entity_t root = ecs_new(world);
    ecs_set(world, root, Position, {0, 0, 0});
    ecs_add_id(world, root, tag);
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, TexFootprint, {.filter = tag, .slice = 1, .min_size = 0.5f});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 0);

    ecs_entity_t hut = ecs_new_w_pair(world, EcsChildOf, root);
    ecs_set(world, hut, Position, {0, 1, 0});
    ecs_set(world, hut, Box, {4, 2, 4});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 1);

    ecs_set(world, hut, Box, {8, 2, 4});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    const TexFootprintShape *s = ecs_vec_first(&ecs_get(world, fp, TexFootprint)->shapes);
    test_assert(fabsf(glm_max(s->half[0], s->half[1]) - 4) < 1e-4f);

    ecs_delete(world, hut);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 0);

    ecs_fini(world);
}

void Footprint_reparented(void) {
    // textures/graph
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t tag = ecs_new(world);
    ecs_entity_t root = ecs_new(world);
    ecs_set(world, root, Position, {0, 0, 0});
    ecs_add_id(world, root, tag);
    ecs_entity_t other = ecs_new(world);
    ecs_set(world, other, Position, {0, 0, 0});
    ecs_entity_t hut = ecs_new_w_pair(world, EcsChildOf, other);
    ecs_set(world, hut, Position, {0, 1, 0});
    ecs_set(world, hut, Box, {4, 2, 4});
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, TexFootprint, {.filter = tag, .slice = 1, .min_size = 0.5f});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 0);

    ecs_add_pair(world, hut, EcsChildOf, root);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 1);

    ecs_add_pair(world, hut, EcsChildOf, other);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 0);

    ecs_fini(world);
}

void Footprint_parent_hierarchy(void) {
    // textures/graph
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t tag = ecs_new(world);
    ecs_entity_t root = ecs_new(world);
    ecs_set(world, root, Position, {0, 0, 0});
    ecs_add_id(world, root, tag);
    ecs_entity_t other = ecs_new(world);
    ecs_set(world, other, Position, {50, 0, 0});
    ecs_entity_t mid = ecs_new_w_parent(world, other, NULL);
    ecs_set(world, mid, Position, {0, 0, 0});
    ecs_entity_t rock = ecs_new_w_parent(world, mid, NULL);
    ecs_set(world, rock, Position, {0, 1, 0});
    ecs_set(world, rock, Box, {2, 2, 2});
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, TexFootprint, {.filter = tag, .slice = 1, .min_size = 0.5f});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 0);

    ecs_entity_t hut = ecs_new_w_parent(world, root, NULL);
    ecs_set(world, hut, Position, {0, 1, 0});
    ecs_set(world, hut, Box, {4, 2, 4});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 1);

    ecs_add_id(world, other, tag);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 2);

    ecs_fini(world);
}

void Footprint_became_dynamic(void) {
    // textures/graph
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t tag = ecs_new(world);
    ecs_entity_t root = ecs_new(world);
    ecs_set(world, root, Position, {0, 0, 0});
    ecs_add_id(world, root, tag);
    ecs_entity_t arm = ecs_new_w_pair(world, EcsChildOf, root);
    ecs_set(world, arm, Position, {0, 10, 0});
    ecs_entity_t boom = ecs_new_w_pair(world, EcsChildOf, arm);
    ecs_set(world, boom, Position, {6, 0, 0});
    ecs_set(world, boom, Box, {12, 1, 1});
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, TexFootprint, {.filter = tag, .slice = 1, .min_size = 0.5f});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 1);

    ecs_add_id(world, arm, DynamicTransform);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 0);

    ecs_remove_id(world, arm, DynamicTransform);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 1);

    ecs_fini(world);
}

void Footprint_settled_not_computed(void) {
    // textures/graph
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t tag = ecs_new(world);
    ecs_entity_t root = ecs_new(world);
    ecs_set(world, root, Position, {0, 0, 0});
    ecs_add_id(world, root, tag);
    ecs_entity_t hut = ecs_new_w_parent(world, root, NULL);
    ecs_set(world, hut, Position, {0, 1, 0});
    ecs_set(world, hut, Box, {4, 2, 4});
    ecs_entity_t other = ecs_new(world);
    ecs_set(world, other, Position, {50, 0, 0});
    ecs_entity_t mid = ecs_new_w_parent(world, other, NULL);
    ecs_set(world, mid, Position, {0, 0, 0});
    ecs_entity_t rock = ecs_new_w_parent(world, mid, NULL);
    ecs_set(world, rock, Position, {0, 1, 0});
    ecs_set(world, rock, Box, {2, 2, 2});
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, TexFootprint, {.filter = tag, .slice = 1, .min_size = 0.5f});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 1);

    TexFootprint *f = ecs_get_mut(world, fp, TexFootprint);
    ecs_vec_clear(&f->shapes);
    ecs_set(world, rock, Position, {0, 2, 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 0);

    ecs_set(world, hut, Position, {0, 2, 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_vec_count(&ecs_get(world, fp, TexFootprint)->shapes), 1);

    ecs_fini(world);
}
