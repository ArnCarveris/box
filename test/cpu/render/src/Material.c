/**
 * @file Material.c
 * @brief Tests for the material defaults the draws write into the material table and into the
 * shading of the 2D instances.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include "draw.h"
#include "draw_batch.h"
#include "draw_material.h"
#include "draw_transition.h"
#include "textures.h"
#include "packet_material.h"
#include "packet_texture_graph.h"
#include <box_render_null.h>
#include "stats.h"
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

void Material_default_roughness_without_material(void) {
    // materials/pbr
    box_render_shading_t inst = {0};
    box_render_material_t record = {0};
    box_draw_material_t material = {0};
    box_draws_material(&inst, &material);
    test_flt(inst.material[0], 0);
    test_flt(inst.material[1], 1);
    box_draws_material_pack(&record, &material);
    test_flt(record.metallic, 0);
    test_flt(record.roughness, 1);
    test_uint(record.color, 204u | (204u << 8) | (204u << 16));
    test_flt(record.uv[0], 1);
    test_flt(record.uv[1], 1);

    PbrMaterial pbr = { .metallic = 0.25f, .roughness = 0.3f };
    material.pbr = &pbr;
    box_draws_material(&inst, &material);
    test_flt(inst.material[0], 0.25f);
    test_flt(inst.material[1], 0.3f);
    box_draws_material_pack(&record, &material);
    test_flt(record.metallic, 0.25f);
    test_flt(record.roughness, 0.3f);
}

void Material_default_roughness_metallic_only(void) {
    // materials/pbr
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_assert(ecs_script_run(world, "materials",
        "using box.material\n"
        "added {}\n"
        "metal { PbrMaterial: {metallic: 1} }\n"
        "rough { PbrMaterial: {roughness: 0.3} }\n", NULL) == 0);

    ecs_entity_t added = ecs_lookup(world, "added");
    ecs_add(world, added, PbrMaterial);
    const PbrMaterial *pbr = ecs_get(world, added, PbrMaterial);
    test_assert(pbr != NULL);
    test_flt(pbr->metallic, 0);
    test_flt(pbr->roughness, 1);

    pbr = ecs_get(world, ecs_lookup(world, "metal"), PbrMaterial);
    test_assert(pbr != NULL);
    test_flt(pbr->metallic, 1);
    test_flt(pbr->roughness, 1);

    pbr = ecs_get(world, ecs_lookup(world, "rough"), PbrMaterial);
    test_assert(pbr != NULL);
    test_flt(pbr->metallic, 0);
    test_flt(pbr->roughness, 0.3f);

    box_render_material_t record = {0};
    box_draws_material_pack(&record, &(box_draw_material_t){
        .pbr = ecs_get(world, ecs_lookup(world, "metal"), PbrMaterial)});
    test_flt(record.metallic, 1);
    test_flt(record.roughness, 1);

    ecs_fini(world);
}

void Material_alpha_cutoff_instance(void) {
    // materials/cutout
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t e = ecs_new(world);
    ecs_add(world, e, AlphaCutoff);
    test_flt(ecs_get(world, e, AlphaCutoff)->value, 0.5f);
    ecs_fini(world);

    box_render_material_t record = {0};
    AlphaCutoff mid = {0.3f}, high = {2}, low = {-1};
    box_draws_material_pack(&record, &(box_draw_material_t){ .fade = 1 });
    test_flt(record.cutoff, 0);
    box_draws_material_pack(&record, &(box_draw_material_t){ .cutoff = &mid, .fade = 1 });
    test_flt(record.cutoff, 0.3f);
    box_draws_material_pack(&record, &(box_draw_material_t){ .cutoff = &high, .fade = 1 });
    test_flt(record.cutoff, 1);
    box_draws_material_pack(&record, &(box_draw_material_t){ .cutoff = &low, .fade = 1 });
    test_flt(record.cutoff, 0);

    Shape2D shape = {0};
    test_bool(box_draws_cutout(&mid, NULL), true);
    test_bool(box_draws_cutout(NULL, NULL), false);
    test_bool(box_draws_cutout(&mid, &shape), false);

    BlendMode blend = AlphaBlend;
    BlendMode opaque = Opaque;
    test_int(box_draws_blend(NULL, 0.4f, false), AlphaBlend);
    test_int(box_draws_blend(NULL, 0.4f, true), Opaque);
    test_int(box_draws_blend(&opaque, 0.0f, true), Opaque);
    test_int(box_draws_blend(&blend, 1.0f, true), AlphaBlend);
}

/** Find the batch of a mesh in the last packet of a null backend.
 *
 * @param null The backend
 * @param mesh The mesh handle
 * @return The batch, NULL when the packet has none of the mesh
 */
static const box_render_batch_t* cutout_batch(
    const box_render_null_t *null,
    uint32_t mesh)
{
    const box_render_batch_t *result = NULL;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&null->last.batches); i ++) {
        const box_render_batch_t *b = ecs_vec_get_t(&null->last.batches, box_render_batch_t, i);
        if (b->mesh == mesh) {
            result = b;
        }
    }

    return result;
}

/** Add a polygon of a side count, whose mesh is its own.
 *
 * @param world The world
 * @param sides Sides of the polygon
 * @return The shape
 */
static ecs_entity_t cutout_shape(
    ecs_world_t *world,
    int32_t sides)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {(float)sides, 0, 0});
    ecs_set(world, e, NGon, {.sides = sides, .radius = 0.5f});

    return e;
}

/** Get the mesh handle a shape draws with.
 *
 * @param world The world
 * @param e The shape
 * @return The mesh handle
 */
static uint32_t cutout_mesh(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const ShapeMesh *shape = ecs_get(world, e, ShapeMesh);
    test_assert(shape != NULL);

    return shape->mesh;
}

void Material_alpha_cutoff_batches(void) {
    // materials/cutout
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_singleton_set(world, Scene, {.baked = true, .reflections = true, .punctual_shadows = true,
        .cookies = true, .environment = true, .aerial_perspective = true});
    ecs_set(world, ecs_new(world), MeshShader, {.alpha_cutout = true});
    ecs_set(world, ecs_new(world), MeshShader, {.alpha_cutout = true, .blend = AlphaBlend});
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 10});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});

    ecs_entity_t plain = cutout_shape(world, 3);
    ecs_entity_t faded = cutout_shape(world, 4);
    ecs_set(world, faded, AlphaCutoff, {0.5f});
    ecs_set(world, faded, Opacity, {0.4f});
    ecs_entity_t blended = cutout_shape(world, 5);
    ecs_set(world, blended, AlphaCutoff, {0.5f});
    ecs_set(world, blended, BlendMode, {AlphaBlend});
    ecs_progress(world, 0);
    box_render_sync(world);

    const box_render_batch_t *b = cutout_batch(null, cutout_mesh(world, plain));
    test_assert(b != NULL);
    test_bool(b->cutout, false);
    test_int(b->blend, Opaque);
    b = cutout_batch(null, cutout_mesh(world, faded));
    test_assert(b != NULL);
    test_bool(b->cutout, true);
    test_int(b->blend, Opaque);
    test_int(b->view, -1);
    test_bool(b->shadow, true);
    test_bool(b->listed, false);
    b = cutout_batch(null, cutout_mesh(world, blended));
    test_assert(b != NULL);
    test_bool(b->cutout, true);
    test_int(b->blend, AlphaBlend);
    test_int(b->view, 0);
    test_bool(b->listed, true);

    ecs_remove(world, faded, AlphaCutoff);
    ecs_add(world, plain, AlphaCutoff);
    ecs_progress(world, 0);
    box_render_sync(world);

    b = cutout_batch(null, cutout_mesh(world, plain));
    test_assert(b != NULL);
    test_bool(b->cutout, true);
    test_int(b->blend, Opaque);
    b = cutout_batch(null, cutout_mesh(world, faded));
    test_assert(b != NULL);
    test_bool(b->cutout, false);
    test_int(b->blend, AlphaBlend);
    test_int(b->view, 0);

    ecs_fini(world);
    box_render_null_free(null);
}

void Material_alpha_cutoff_prefab_and_dynamic(void) {
    // materials/cutout
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_singleton_set(world, Scene, {.baked = true, .reflections = true, .punctual_shadows = true,
        .cookies = true, .environment = true, .aerial_perspective = true});
    ecs_set(world, ecs_new(world), MeshShader, {.alpha_cutout = true});
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 10});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});

    ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, prefab, NGon, {.sides = 6, .radius = 0.5f});
    ecs_set(world, prefab, AlphaCutoff, {0.25f});
    ecs_set(world, prefab, Opacity, {0.5f});
    ecs_entity_t inst = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, inst, Position, {1, 0, 0});
    ecs_entity_t dynamic = cutout_shape(world, 7);
    ecs_add(world, dynamic, DynamicMaterial);
    ecs_set(world, dynamic, AlphaCutoff, {0.25f});
    ecs_set(world, dynamic, Opacity, {1.0f});
    ecs_progress(world, 0);
    box_render_sync(world);

    const AlphaCutoff *cutoff = ecs_get(world, inst, AlphaCutoff);
    test_assert(cutoff != NULL);
    test_flt(cutoff->value, 0.25f);
    const box_render_batch_t *b = cutout_batch(null, cutout_mesh(world, inst));
    test_assert(b != NULL);
    test_bool(b->cutout, true);
    test_int(b->blend, Opaque);
    b = cutout_batch(null, cutout_mesh(world, dynamic));
    test_assert(b != NULL);
    test_bool(b->cutout, true);

    ecs_get_mut(world, dynamic, Opacity)->value = 0.5f;
    ecs_progress(world, 0);
    box_render_sync(world);
    b = cutout_batch(null, cutout_mesh(world, dynamic));
    test_assert(b != NULL);
    test_bool(b->cutout, true);
    test_int(b->blend, Opaque);
    test_int(b->view, -1);

    ecs_fini(world);
    box_render_null_free(null);
}

/** The record holds the values and the attenuation color of a Transmission and its defaults
 * without one; a transition of another component encodes the record again with them. */
void Material_transmission_pack(void) {
    // materials/transmission
    box_render_material_t record;
    ecs_os_memset_t(&record, 0x55, box_render_material_t);
    box_draws_material_pack(&record, &(box_draw_material_t){ .fade = 1 });
    test_flt(record.transmission_factor, 0);
    test_flt(record.ior, 1.5f);
    test_flt(record.thickness_factor, 0);
    test_flt(record.attenuation_distance, 1e10f);
    test_uint(record.attenuation_color, 0xFFFFFFu);

    Transmission glass = {
        .transmission_factor = 0.9f,
        .ior = 1.45f,
        .thickness_factor = 0.5f,
        .attenuation_distance = 2,
        .attenuation_color = { 75, 200, 254 }
    };
    PbrMaterial pbr = { .metallic = 0.25f, .roughness = 0.125f };
    box_draws_material_pack(&record, &(box_draw_material_t){
        .transmission = &glass, .pbr = &pbr, .fade = 1 });
    test_flt(record.transmission_factor, 0.9f);
    test_flt(record.ior, 1.45f);
    test_flt(record.thickness_factor, 0.5f);
    test_flt(record.attenuation_distance, 2);
    test_uint(record.attenuation_color, 75u | (200u << 8) | (254u << 16));
    test_flt(record.metallic, 0.25f);
    test_flt(record.roughness, 0.125f);
    test_uint(record.color, 204u | (204u << 8) | (204u << 16));

    box_draw_transition_material_t target;
    box_render_material_t encoded;
    box_draws_transition_target(&target, &(box_draw_material_t){
        .transmission = &glass, .pbr = &pbr, .fade = 1 }, BOX_DRAW_TRANSITION_TABLE);
    box_draws_transition_encode(&target, &encoded);
    test_assert(!ecs_os_memcmp_t(&encoded, &record, box_render_material_t));
}

/** Count the batches of the extract that hold an entity.
 *
 * @param d The state of the batches
 * @param e The entity
 * @param found Receives the last batch that holds it
 * @return The number of slots of the entity over every batch
 */
static int32_t transmission_slots(
    box_render_draws_t *d,
    ecs_entity_t e,
    box_draw_batch_t **found)
{
    int32_t i, s, result = 0;
    for (i = 0; i < ecs_vec_count(&d->batches); i ++) {
        box_draw_batch_t *b = box_draws_batch(d, i);
        if (!b->alive) {
            continue;
        }

        for (s = 0; s < ecs_vec_count(&b->entities); s ++) {
            if (*ecs_vec_get_t(&b->entities, ecs_entity_t, s) == e) {
                *found = b;
                result ++;
            }
        }
    }

    return result;
}

/** Get the state of the batches of a world.
 *
 * @param world The world
 * @return The state
 */
static box_render_draws_t* transmission_draws(
    ecs_world_t *world)
{
    box_render_draws_t *d = box_draws_state(world);
    test_assert(d != NULL);

    return d;
}

/** Where a component of a permutation is: missing, on the instance or on its prefab */
#define TRANSMISSION_NONE (0)
#define TRANSMISSION_OWNED (1)
#define TRANSMISSION_INHERITED (2)

/** Set a component of a permutation where it goes.
 *
 * @param world The world
 * @param where TRANSMISSION_NONE, _OWNED or _INHERITED
 * @param inst The instance
 * @param prefab Its prefab
 * @param id The component
 * @param size Size of the component
 * @param value Value of the component
 */
static void transmission_place(
    ecs_world_t *world,
    int32_t where,
    ecs_entity_t inst,
    ecs_entity_t prefab,
    ecs_id_t id,
    size_t size,
    const void *value)
{
    if (where == TRANSMISSION_OWNED) {
        ecs_set_id(world, inst, id, size, value);
    } else if (where == TRANSMISSION_INHERITED) {
        ecs_set_id(world, prefab, id, size, value);
    }
}

void Material_transmission_override_permutations(void) {
    // materials/transmission
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_singleton_set(world, Scene, {.baked = true, .reflections = true, .punctual_shadows = true,
        .cookies = true, .environment = true, .aerial_perspective = true});
    ecs_set(world, ecs_new(world), MeshShader, {.transmission = true});
    ecs_set(world, ecs_new(world), MeshShader, {.alpha_cutout = true, .transmission = true});
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 10});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});

    Transmission glass = {
        .transmission_factor = 0, .ior = 1.5f, .attenuation_distance = 1e10f,
        .attenuation_color = { 255, 255, 255 }
    };
    BlendMode blend = AlphaBlend;
    Opacity opacity = { 0.5f };
    AlphaCutoff cutoff = { 0.5f };
    Tint tint = { 255, 0, 0, 128 };
    ecs_entity_t shapes[2 * 3 * 3 * 3 * 3];
    int32_t count = 0, t, m, o, c, n;
    for (t = TRANSMISSION_OWNED; t <= TRANSMISSION_INHERITED; t ++) {
        for (m = 0; m < 3; m ++) {
            for (o = 0; o < 3; o ++) {
                for (c = 0; c < 3; c ++) {
                    for (n = 0; n < 3; n ++) {
                        ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
                        ecs_entity_t inst = ecs_new_w_pair(world, EcsIsA, prefab);
                        ecs_set(world, inst, Position, {(float)(count % 10), 0, 0});
                        ecs_set(world, inst, Box, {0.5f, 0.5f, 0.5f});
                        transmission_place(world, t, inst, prefab, ecs_id(Transmission),
                            sizeof(Transmission), &glass);
                        transmission_place(world, m, inst, prefab, ecs_id(BlendMode),
                            sizeof(BlendMode), &blend);
                        transmission_place(world, o, inst, prefab, ecs_id(Opacity),
                            sizeof(Opacity), &opacity);
                        transmission_place(world, c, inst, prefab, ecs_id(AlphaCutoff),
                            sizeof(AlphaCutoff), &cutoff);
                        transmission_place(world, n, inst, prefab, ecs_id(Tint),
                            sizeof(Tint), &tint);
                        shapes[count ++] = inst;
                    }
                }
            }
        }
    }

    int32_t frame;
    for (frame = 0; frame < 2; frame ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
        box_render_draws_t *d = transmission_draws(world);
        int32_t i;
        for (i = 0; i < count; i ++) {
            box_draw_batch_t *b = NULL;
            test_assert(ecs_get(world, shapes[i], Transmission) != NULL);
            if (transmission_slots(d, shapes[i], &b) != 1) {
                printf("permutation %d is in %d batches\n", i,
                    transmission_slots(d, shapes[i], &b));
            }

            test_int(transmission_slots(d, shapes[i], &b), 1);
            test_assert(b != NULL);
            test_bool(b->key.transmissive, true);
            test_int(b->key.blend, AlphaBlend);
            test_bool(b->key.cutout, false);
            test_bool(b->key.shadow, false);
            test_bool(b->key.bake, false);
            test_bool(box_draws_caster(b), false);
        }
    }

    int32_t i, transmissive = 0;
    for (i = 0; i < ecs_vec_count(&null->last.batches); i ++) {
        const box_render_batch_t *b = ecs_vec_get_t(&null->last.batches, box_render_batch_t, i);
        if (b->transmissive) {
            test_int(b->view, 0);
            test_bool(b->listed, true);
            test_bool(b->cutout, false);
            test_int(b->blend, AlphaBlend);
            transmissive += (int32_t)b->instance_count;
        } else {
            test_assert(b->view != -1 || b->instance_count == 0);
        }
    }

    test_int(transmissive, count);

    ecs_fini(world);
    box_render_null_free(null);
}

void Material_transmission_dynamic_material_keeps_batch(void) {
    // materials/transmission
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_singleton_set(world, Scene, {.baked = true, .reflections = true, .punctual_shadows = true,
        .cookies = true, .environment = true, .aerial_perspective = true});
    ecs_set(world, ecs_new(world), MeshShader, {.alpha_cutout = true, .transmission = true});
    ecs_set(world, ecs_new(world), MeshShader, {.alpha_cutout = true});
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 10});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Box, {1, 1, 1});
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_add(world, e, DynamicMaterial);
    ecs_set(world, e, Opacity, {0.5f});
    ecs_set(world, e, AlphaCutoff, {0.25f});
    ecs_set(world, e, Transmission, {.transmission_factor = 1, .ior = 1.5f,
        .attenuation_distance = 1, .attenuation_color = {255, 255, 255}});
    ecs_progress(world, 0);
    box_render_sync(world);
    int32_t batch = ecs_get(world, e, DrawSlot)->batch;
    test_assert(batch >= 0);

    box_render_draws_stats_t stats;
    int32_t i;
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    box_render_draws_stats(world, &stats);
    test_int(stats.processed, 0);
    test_int(ecs_get(world, e, DrawSlot)->batch, batch);
    test_bool(box_draws_batch(transmission_draws(world), batch)->key.transmissive, true);

    ecs_remove(world, e, Transmission);
    ecs_progress(world, 0);
    box_render_sync(world);
    box_draw_batch_t *b = box_draws_batch(transmission_draws(world),
        ecs_get(world, e, DrawSlot)->batch);
    test_bool(b->key.transmissive, false);
    test_bool(b->key.cutout, true);

    ecs_fini(world);
    box_render_null_free(null);
}

/** The record holds the clear coat as two unorm16 clamped to 0..1 and 0 without one or with a
 * strength of 0, and a transition of another component encodes the record again with it. */
void Material_clear_coat_pack(void) {
    // materials/pbr
    box_render_material_t record, plain;
    ecs_os_memset_t(&record, 0x55, box_render_material_t);
    box_draws_material_pack(&record, &(box_draw_material_t){ .fade = 1 });
    test_uint(record.clear_coat, 0);
    test_uint(record.anisotropy, 0);
    test_uint(record.sheen, 0);
    test_uint(record.mapping, 0);
    test_flt(record.mapping_size, 0);
    test_flt(record.diffuse_blur, 0);
    test_uint(record.diffuse_transmission, 0);
    test_flt(record.thickness, 0);
    plain = record;

    ClearCoat full = { .strength = 1, .roughness = 0 };
    box_draws_material_pack(&record, &(box_draw_material_t){ .clear_coat = &full, .fade = 1 });
    test_uint(record.clear_coat, 0xFFFFu);

    ClearCoat half = { .strength = 0.5f, .roughness = 0.25f };
    box_draws_material_pack(&record, &(box_draw_material_t){ .clear_coat = &half, .fade = 1 });
    test_uint(record.clear_coat & 0xFFFFu, 32768u);
    test_uint(record.clear_coat >> 16, 16384u);

    ClearCoat out = { .strength = 2, .roughness = -1 };
    box_draws_material_pack(&record, &(box_draw_material_t){ .clear_coat = &out, .fade = 1 });
    test_uint(record.clear_coat, 0xFFFFu);

    ClearCoat high = { .strength = -1, .roughness = 3 };
    box_draws_material_pack(&record, &(box_draw_material_t){ .clear_coat = &high, .fade = 1 });
    test_uint(record.clear_coat, 0);

    ClearCoat bare = { .strength = 0, .roughness = 0.5f };
    box_draws_material_pack(&record, &(box_draw_material_t){ .clear_coat = &bare, .fade = 1 });
    test_uint(record.clear_coat, 0);

    box_draws_material_pack(&record, &(box_draw_material_t){ .clear_coat = &half, .fade = 1 });
    record.clear_coat = 0;
    test_assert(!ecs_os_memcmp_t(&record, &plain, box_render_material_t));

    PbrMaterial pbr = { .metallic = 0.25f, .roughness = 0.125f };
    box_draws_material_pack(&record, &(box_draw_material_t){
        .clear_coat = &half, .pbr = &pbr, .fade = 1 });
    box_draw_transition_material_t target;
    box_render_material_t encoded;
    box_draws_transition_target(&target, &(box_draw_material_t){
        .clear_coat = &half, .pbr = &pbr, .fade = 1 }, BOX_DRAW_TRANSITION_TABLE);
    box_draws_transition_encode(&target, &encoded);
    test_assert(!ecs_os_memcmp_t(&encoded, &record, box_render_material_t));

    box_render_shading_t a, b;
    box_draws_material(&a, &(box_draw_material_t){ .pbr = &pbr, .fade = 1 });
    box_draws_material(&b, &(box_draw_material_t){
        .clear_coat = &half, .pbr = &pbr, .fade = 1 });
    test_assert(!ecs_os_memcmp_t(&a, &b, box_render_shading_t));
}

/** The record holds the mode and size of MappingObject, the record without a mapping for
 * MappingUv, and a transition of another component encodes the record again with them. */
void Material_texture_mapping_pack(void) {
    // materials/texture_mapping
    box_render_material_t record, plain;
    ecs_os_memset_t(&record, 0x55, box_render_material_t);
    box_draws_material_pack(&record, &(box_draw_material_t){ .fade = 1 });
    test_uint(record.mapping, 0);
    test_flt(record.mapping_size, 0);
    plain = record;

    TextureMapping uv = { .mode = MappingUv, .size = 3 };
    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &uv, .fade = 1 });
    test_assert(!ecs_os_memcmp_t(&record, &plain, box_render_material_t));

    TextureMapping object = { .mode = MappingObject, .size = 2 };
    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &object, .fade = 1 });
    test_uint(record.mapping, MappingObject);
    test_flt(record.mapping_size, 2);
    record.mapping = 0;
    record.mapping_size = 0;
    test_assert(!ecs_os_memcmp_t(&record, &plain, box_render_material_t));

    TextureMapping zero = { .mode = MappingObject, .size = 0 };
    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &zero, .fade = 1 });
    test_uint(record.mapping, MappingObject);
    test_flt(record.mapping_size, 1);

    TextureMapping negative = { .mode = MappingObject, .size = -2 };
    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &negative, .fade = 1 });
    test_flt(record.mapping_size, 1);

    TextureMapping nan = { .mode = MappingObject, .size = NAN };
    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &nan, .fade = 1 });
    test_flt(record.mapping_size, 1);

    TextureTransform tt = { .scale_x = 2, .scale_y = 3, .offset_x = 0.5f, .offset_y = 0.25f };
    box_draws_material_pack(&record, &(box_draw_material_t){
        .mapping = &object, .uv = &tt, .fade = 1 });
    test_uint(record.mapping, MappingObject);
    test_flt(record.mapping_size, 2);
    test_flt(record.uv[0], 2);
    test_flt(record.uv[1], 3);
    test_flt(record.uv[2], 0.5f);
    test_flt(record.uv[3], 0.25f);

    box_draw_transition_material_t target;
    box_render_material_t encoded;
    box_draws_transition_target(&target, &(box_draw_material_t){
        .mapping = &object, .uv = &tt, .fade = 1 }, BOX_DRAW_TRANSITION_TABLE);
    box_draws_transition_encode(&target, &encoded);
    test_assert(!ecs_os_memcmp_t(&encoded, &record, box_render_material_t));
}

/** Create a world that renders with a null backend and has a view.
 *
 * @param null Receives the backend
 * @return The world
 */
static ecs_world_t* mapping_world(
    box_render_null_t **null)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(*null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 10});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});

    return world;
}

/** Run a frame and wait until the backend has its packet.
 *
 * @param world The world
 */
static void mapping_frame(
    ecs_world_t *world)
{
    ecs_progress(world, 0);
    box_render_sync(world);
}

/** Get the record of the MaterialId an entity owns or inherits, as the extract packed it.
 *
 * @param world The world
 * @param e The entity
 * @return The record
 */
static const box_render_material_t* mapping_record(
    ecs_world_t *world,
    ecs_entity_t e)
{
    box_render_draws_t *d = box_draws_state(world);
    test_assert(d != NULL);
    const MaterialId *id = ecs_get(world, e, MaterialId);
    test_assert(id != NULL);
    test_assert(id->value < (uint32_t)ecs_vec_count(&d->materials.records));

    return ecs_vec_get_t(&d->materials.records, box_render_material_t, (int32_t)id->value);
}

/** Create a box with a color and a texture mapping.
 *
 * @param world The world
 * @param x Its x position
 * @param mapping The mapping, NULL for none
 * @return The box
 */
static ecs_entity_t mapping_box(
    ecs_world_t *world,
    float x,
    const TextureMapping *mapping)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {x, 0, 0});
    ecs_set(world, e, Box, {1, 2, 3});
    ecs_set(world, e, Rgb, {200, 100, 50});
    if (mapping) {
        ecs_set_ptr(world, e, TextureMapping, mapping);
    }

    return e;
}

/** The record of a MappingFit holds mode 4 and the size without a blend, and with a TextureFit
 * mode 5, its caps, the repeats across the caps and the repeats of the wall in the UV scale. */
void Material_texture_mapping_fit_pack(void) {
    // materials/texture_mapping
    box_render_material_t record, plain;
    ecs_os_memset_t(&record, 0x55, box_render_material_t);
    box_draws_material_pack(&plain, &(box_draw_material_t){ .fade = 1 });

    TextureMapping fit = { .mode = MappingFit, .size = 2, .blend = 0.5f };
    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &fit, .fade = 1 });
    test_uint(record.mapping, BOX_RENDER_MAPPING_FIT);
    test_flt(record.mapping_size, 2);
    test_flt(record.uv[0], 1);
    test_flt(record.uv[1], 1);
    record.mapping = 0;
    record.mapping_size = 0;
    test_assert(!ecs_os_memcmp_t(&record, &plain, box_render_material_t));

    TextureMapping zero = { .mode = MappingFit, .size = 0 };
    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &zero, .fade = 1 });
    test_uint(record.mapping, BOX_RENDER_MAPPING_FIT);
    test_flt(record.mapping_size, 1);

    TextureFit round = { .wall_u = 5, .wall_v = 2, .cap_u = 3, .cap_v = 1,
        .caps = BOX_TEXTURE_FIT_BOTTOM };
    box_draws_material_pack(&record, &(box_draw_material_t){
        .mapping = &fit, .fit = &round, .fade = 1 });
    test_uint(record.mapping & 0xff, BOX_RENDER_MAPPING_FIT_UV);
    test_uint((record.mapping >> BOX_RENDER_MAPPING_CAPS_SHIFT) & 0xff, BOX_TEXTURE_FIT_BOTTOM);
    test_uint(record.mapping >> 16, 0x3c00);
    test_flt(record.mapping_size, 3);
    test_flt(record.uv[0], 5);
    test_flt(record.uv[1], 2);

    TextureTransform tt = { .scale_x = 2, .scale_y = 4, .offset_x = 0.5f, .offset_y = 0.25f };
    box_draws_material_pack(&record, &(box_draw_material_t){
        .mapping = &fit, .fit = &round, .uv = &tt, .fade = 1 });
    test_uint(record.mapping >> 16, 0x4400);
    test_flt(record.mapping_size, 6);
    test_flt(record.uv[0], 10);
    test_flt(record.uv[1], 8);
    test_flt(record.uv[2], 0.5f);
    test_flt(record.uv[3], 0.25f);

    TextureMapping object = { .mode = MappingObject, .size = 2 };
    box_draws_material_pack(&record, &(box_draw_material_t){
        .mapping = &object, .fit = &round, .fade = 1 });
    test_uint(record.mapping, MappingObject);
    test_flt(record.mapping_size, 2);
    test_flt(record.uv[0], 1);
}

/** A round shape that inherits a MappingFit gets a TextureFit and a material slot of its own,
 * with whole repeats from its size; a faceted one fits its facets; a Box gets none and shares the
 * slot of its prefab. */
void Material_texture_mapping_fit_shapes(void) {
    // materials/texture_mapping
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, prefab, Rgb, {200, 100, 50});
    ecs_set(world, prefab, TextureMapping, {.mode = MappingFit, .size = 1});

    ecs_entity_t box = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, box, Box, {3.4f, 1.7f, 0.5f});
    ecs_entity_t cylinder = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, cylinder, Position, {4, 0, 0});
    ecs_set(world, cylinder, Cylinder, {.length = 2, .radius = 0.5f, .smooth = true});
    ecs_entity_t faceted = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, faceted, Position, {8, 0, 0});
    ecs_set(world, faceted, Cylinder, {.length = 2, .radius = 0.5f, .segments = 8});
    ecs_entity_t cone = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, cone, Position, {12, 0, 0});
    ecs_set(world, cone, Cone, {.length = 4, .radius = 3, .smooth = true});
    ecs_entity_t sphere = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, sphere, Position, {16, 0, 0});
    ecs_set(world, sphere, Sphere, {.radius = 0.02f, .smooth = true});
    mapping_frame(world);
    mapping_frame(world);

    test_assert(!ecs_has(world, prefab, TextureFit));
    test_assert(!ecs_has(world, box, TextureFit));
    test_uint(ecs_get(world, box, MaterialId)->value, ecs_get(world, prefab, MaterialId)->value);
    test_uint(mapping_record(world, box)->mapping, BOX_RENDER_MAPPING_FIT);
    test_flt(mapping_record(world, box)->mapping_size, 1);

    const TextureFit *fit = ecs_get(world, cylinder, TextureFit);
    test_assert(fit != NULL);
    test_assert(ecs_owns(world, cylinder, TextureFit));
    test_flt(fit->wall_u, 3);
    test_flt(fit->wall_v, 2);
    test_flt(fit->cap_u, 1);
    test_flt(fit->cap_v, 1);
    test_uint(fit->caps, BOX_TEXTURE_FIT_TOP | BOX_TEXTURE_FIT_BOTTOM);
    test_assert(ecs_get(world, cylinder, MaterialId)->value !=
        ecs_get(world, prefab, MaterialId)->value);
    const box_render_material_t *record = mapping_record(world, cylinder);
    test_uint(record->mapping, BOX_RENDER_MAPPING_FIT_UV | (3u << 8) | (0x3c00u << 16));
    test_flt(record->mapping_size, 1);
    test_flt(record->uv[0], 3);
    test_flt(record->uv[1], 2);
    test_uint(record->color, 200u | (100u << 8) | (50u << 16));

    fit = ecs_get(world, faceted, TextureFit);
    test_assert(fit != NULL);
    test_flt(fit->wall_u, 4);
    test_flt(fit->wall_v, 2);

    fit = ecs_get(world, cone, TextureFit);
    test_assert(fit != NULL);
    test_flt(fit->wall_u, 19);
    test_flt(fit->wall_v, 5);
    test_flt(fit->cap_u, 6);
    test_flt(fit->cap_v, 6);
    test_uint(fit->caps, BOX_TEXTURE_FIT_BOTTOM);

    fit = ecs_get(world, sphere, TextureFit);
    test_assert(fit != NULL);
    test_flt(fit->wall_u, 1);
    test_assert(fit->wall_v > 0.06f && fit->wall_v < 0.07f);
    test_uint(fit->caps, 0);

    ecs_fini(world);
    box_render_null_free(null);
}

/** An Arch with an opening and an ArchPanel that inherit a MappingFit get a TextureFit with the
 * sides of their bounds whose faces fit the bounds, the repeats across their depth and along
 * the faces around the opening or the edge, packed as mode 6; an Arch without an opening and a
 * Stairs fit their bounds. */
void Material_texture_mapping_fit_arch(void) {
    // materials/texture_mapping
    box_render_material_t record;
    TextureMapping mapping = { .mode = MappingFit, .size = 2 };
    TextureFit faces = { .wall_u = 2, .wall_v = 7, .bounds = 63 };
    box_draws_material_pack(&record, &(box_draw_material_t){
        .mapping = &mapping, .fit = &faces, .fade = 1 });
    test_uint(record.mapping, BOX_RENDER_MAPPING_FIT_FACES |
        (63u << BOX_RENDER_MAPPING_SIDES_SHIFT) | (0x4700u << 16));
    test_flt(record.mapping_size, 2);
    test_flt(record.uv[0], 1);
    test_flt(record.uv[1], 1);
    TextureTransform tt = { .scale_x = 2, .scale_y = 4, .offset_x = 0.5f, .offset_y = 0.25f };
    box_draws_material_pack(&record, &(box_draw_material_t){
        .mapping = &mapping, .fit = &faces, .uv = &tt, .fade = 1 });
    test_uint(record.mapping >> 16, 0x4f00);
    test_flt(record.mapping_size, 2);
    test_flt(record.uv[0], 2);
    test_flt(record.uv[1], 4);
    test_flt(record.uv[2], 0.5f);
    test_flt(record.uv[3], 0.25f);

    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, prefab, Rgb, {200, 100, 50});
    ecs_set(world, prefab, TextureMapping, {.mode = MappingFit, .size = 1});

    ecs_entity_t arch = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, arch, Position, {0, 0, 0});
    ecs_set(world, arch, Arch, {.x = 4, .y = 3, .z = 1, .opening = 0.5f, .spring = 0.5f,
        .segments = 16});
    ecs_entity_t sill = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, sill, Position, {6, 0, 0});
    ecs_set(world, sill, Arch, {.x = 4, .y = 3, .z = 1, .opening = 0.5f, .spring = 0.5f,
        .sill = 0.2f, .segments = 16});
    ecs_entity_t block = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, block, Position, {12, 0, 0});
    ecs_set(world, block, Arch, {.x = 4, .y = 3, .z = 1, .spring = 0.5f, .segments = 16});
    ecs_entity_t panel = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, panel, Position, {18, 0, 0});
    ecs_set(world, panel, ArchPanel, {.x = 2, .y = 4, .z = 0.25f, .end = 1, .segments = 16});
    ecs_entity_t stairs = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, stairs, Position, {24, 0, 0});
    ecs_set(world, stairs, Stairs, {.x = 2, .y = 2, .z = 3, .steps = 6});
    mapping_frame(world);
    mapping_frame(world);

    const TextureFit *fit = ecs_get(world, arch, TextureFit);
    test_assert(fit != NULL);
    test_assert(ecs_owns(world, arch, TextureFit));
    test_flt(fit->wall_u, 1);
    test_flt(fit->wall_v, 6);
    test_uint(fit->caps, 0);
    test_uint(fit->bounds, BOX_TEXTURE_FIT_POS_X | BOX_TEXTURE_FIT_NEG_X |
        BOX_TEXTURE_FIT_POS_Y | BOX_TEXTURE_FIT_NEG_Y | BOX_TEXTURE_FIT_POS_Z |
        BOX_TEXTURE_FIT_NEG_Z);
    test_assert(ecs_get(world, arch, MaterialId)->value !=
        ecs_get(world, prefab, MaterialId)->value);
    const box_render_material_t *r = mapping_record(world, arch);
    test_uint(r->mapping, BOX_RENDER_MAPPING_FIT_FACES | (63u << 8) | (0x4600u << 16));
    test_flt(r->mapping_size, 1);
    test_flt(r->uv[0], 1);
    test_flt(r->uv[1], 1);
    test_uint(r->color, 200u | (100u << 8) | (50u << 16));

    fit = ecs_get(world, sill, TextureFit);
    test_assert(fit != NULL);
    test_flt(fit->wall_v, 7);
    test_uint(fit->bounds, 63);

    test_assert(!ecs_has(world, block, TextureFit));
    test_uint(mapping_record(world, block)->mapping, BOX_RENDER_MAPPING_FIT);

    fit = ecs_get(world, panel, TextureFit);
    test_assert(fit != NULL);
    test_flt(fit->wall_u, 0.25f);
    test_flt(fit->wall_v, 9);
    test_uint(fit->bounds, BOX_TEXTURE_FIT_NEG_Y | BOX_TEXTURE_FIT_POS_Z |
        BOX_TEXTURE_FIT_NEG_Z);
    test_uint(mapping_record(world, panel)->mapping & 0xff, BOX_RENDER_MAPPING_FIT_FACES);

    test_assert(!ecs_has(world, stairs, TextureFit));
    test_uint(mapping_record(world, stairs)->mapping, BOX_RENDER_MAPPING_FIT);

    ecs_set(world, arch, Scale, {2, 2, 2});
    mapping_frame(world);
    mapping_frame(world);
    fit = ecs_get(world, arch, TextureFit);
    test_flt(fit->wall_u, 2);
    test_flt(fit->wall_v, 12);
    test_uint(mapping_record(world, arch)->mapping >> 16, 0x4a00);

    ecs_fini(world);
    box_render_null_free(null);
}

/** An IcoSphere that inherits a MappingFit fits whole repeats to its UVs like a Sphere, which run
 * around the axis and from pole to pole. */
void Material_texture_mapping_fit_icosphere(void) {
    // materials/texture_mapping
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, prefab, Rgb, {200, 100, 50});
    ecs_set(world, prefab, TextureMapping, {.mode = MappingFit, .size = 1});

    ecs_entity_t ico = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, ico, Position, {0, 0, 0});
    ecs_set(world, ico, IcoSphere, {.segments = 2, .smooth = true, .radius = 0.5f});
    mapping_frame(world);
    mapping_frame(world);

    const TextureFit *fit = ecs_get(world, ico, TextureFit);
    test_assert(fit != NULL);
    test_flt(fit->wall_u, 3);
    test_flt(fit->wall_v, 2);
    test_uint(fit->caps, 0);
    test_uint(fit->bounds, 0);
    test_uint(mapping_record(world, ico)->mapping & 0xff, BOX_RENDER_MAPPING_FIT_UV);
    test_flt(mapping_record(world, ico)->uv[0], 3);
    test_flt(mapping_record(world, ico)->uv[1], 2);

    ecs_fini(world);
    box_render_null_free(null);
}

/** A Lathe, whose UVs follow its profile, that inherits a MappingFit keeps its own UVs instead of
 * projecting the bounds of a unit mesh it does not have. */
void Material_texture_mapping_fit_lathe(void) {
    // materials/texture_mapping
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, prefab, Rgb, {200, 100, 50});
    ecs_set(world, prefab, TextureMapping, {.mode = MappingFit, .size = 1});

    ecs_entity_t profile = ecs_new(world);
    Path2D path = { .start = {1, -1} };
    ecs_vec_init_t(NULL, &path.segments, PathSegment2D, 1);
    ecs_vec_set_count_t(NULL, &path.segments, PathSegment2D, 1);
    *ecs_vec_first_t(&path.segments, PathSegment2D) =
        (PathSegment2D){ .kind = PathLine, .end = {1, 1} };
    ecs_set_ptr(world, profile, Path2D, &path);
    ecs_vec_fini_t(NULL, &path.segments, PathSegment2D);

    ecs_entity_t lathe = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, lathe, Position, {0, 0, 0});
    ecs_set(world, lathe, Lathe, {.profile = profile, .cap_start = true, .cap_end = true});
    mapping_frame(world);
    mapping_frame(world);

    const TextureFit *fit = ecs_get(world, lathe, TextureFit);
    test_assert(fit != NULL);
    test_flt(fit->wall_u, 1);
    test_flt(fit->wall_v, 1);
    test_uint(fit->caps, 0);
    test_uint(fit->bounds, 0);
    test_uint(mapping_record(world, lathe)->mapping & 0xff, BOX_RENDER_MAPPING_FIT_UV);
    test_flt(mapping_record(world, lathe)->uv[0], 1);
    test_flt(mapping_record(world, lathe)->uv[1], 1);

    ecs_fini(world);
    box_render_null_free(null);
}

/** The TextureFit follows the scale, the shape and the size of the mapping, and goes with the
 * MappingFit. */
void Material_texture_mapping_fit_updates(void) {
    // materials/texture_mapping
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, Cylinder, {.length = 2, .radius = 0.5f, .smooth = true});
    ecs_set(world, e, Rgb, {200, 100, 50});
    ecs_set(world, e, TextureMapping, {.mode = MappingFit, .size = 1});
    mapping_frame(world);
    mapping_frame(world);
    test_flt(ecs_get(world, e, TextureFit)->wall_u, 3);
    test_flt(mapping_record(world, e)->uv[0], 3);

    ecs_set(world, e, Scale, {2, 1.5f, 2});
    mapping_frame(world);
    mapping_frame(world);
    const TextureFit *fit = ecs_get(world, e, TextureFit);
    test_flt(fit->wall_u, 6);
    test_flt(fit->wall_v, 3);
    test_flt(fit->cap_u, 2);
    test_flt(fit->cap_v, 2);
    test_flt(mapping_record(world, e)->uv[0], 6);
    test_flt(mapping_record(world, e)->uv[1], 3);
    test_flt(mapping_record(world, e)->mapping_size, 2);

    ecs_set(world, e, TextureMapping, {.mode = MappingFit, .size = 2});
    mapping_frame(world);
    test_flt(ecs_get(world, e, TextureFit)->wall_u, 3);
    test_flt(mapping_record(world, e)->uv[0], 3);

    ecs_set(world, e, Cylinder, {.length = 8, .radius = 0.5f, .smooth = true});
    mapping_frame(world);
    mapping_frame(world);
    test_flt(ecs_get(world, e, TextureFit)->wall_v, 6);
    test_flt(mapping_record(world, e)->uv[1], 6);

    ecs_set(world, e, TextureMapping, {.mode = MappingObject, .size = 2});
    mapping_frame(world);
    test_assert(!ecs_has(world, e, TextureFit));
    test_uint(mapping_record(world, e)->mapping, MappingObject);
    test_flt(mapping_record(world, e)->mapping_size, 2);
    test_flt(mapping_record(world, e)->uv[0], 1);

    ecs_fini(world);
    box_render_null_free(null);
}

/** A frame in which no input of a TextureFit changed fits no shape, however many have one. */
void Material_texture_mapping_fit_idle(void) {
    // materials/texture_mapping
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, prefab, Rgb, {200, 100, 50});
    ecs_set(world, prefab, TextureMapping, {.mode = MappingFit, .size = 1});
    int32_t i;
    for (i = 0; i < 100; i ++) {
        ecs_entity_t e = ecs_new_w_pair(world, EcsIsA, prefab);
        ecs_set(world, e, Position, {(float)i, 0, 0});
        ecs_set(world, e, Cylinder, {.length = 2, .radius = 0.5f, .smooth = true});
    }

    mapping_frame(world);
    mapping_frame(world);
    mapping_frame(world);
    box_render_draws_stats_t stats;
    box_render_draws_stats(world, &stats);
    test_int(stats.fitted, 0);
    mapping_frame(world);
    box_render_draws_stats(world, &stats);
    test_int(stats.fitted, 0);

    ecs_fini(world);
    box_render_null_free(null);
}

/** A shape refits when the Scale of an ancestor changes its world scale, and only that shape. */
void Material_texture_mapping_fit_parent_scale(void) {
    // materials/texture_mapping
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    ecs_entity_t parent = ecs_new(world);
    ecs_set(world, parent, Position, {0, 0, 0});
    ecs_entity_t e = ecs_new_w_pair(world, EcsChildOf, parent);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, Cylinder, {.length = 2, .radius = 0.5f, .smooth = true});
    ecs_set(world, e, Rgb, {200, 100, 50});
    ecs_set(world, e, TextureMapping, {.mode = MappingFit, .size = 1});
    ecs_entity_t other = ecs_new(world);
    ecs_set(world, other, Position, {4, 0, 0});
    ecs_set(world, other, Cylinder, {.length = 2, .radius = 0.5f, .smooth = true});
    ecs_set(world, other, TextureMapping, {.mode = MappingFit, .size = 1});
    mapping_frame(world);
    mapping_frame(world);
    test_flt(ecs_get(world, e, TextureFit)->wall_u, 3);
    test_flt(ecs_get(world, e, TextureFit)->wall_v, 2);

    ecs_set(world, parent, Scale, {2, 3, 2});
    mapping_frame(world);
    box_render_draws_stats_t stats;
    box_render_draws_stats(world, &stats);
    test_int(stats.fitted, 1);
    const TextureFit *fit = ecs_get(world, e, TextureFit);
    test_flt(fit->wall_u, 6);
    test_flt(fit->wall_v, 6);
    test_flt(mapping_record(world, e)->uv[0], 6);
    test_flt(mapping_record(world, e)->uv[1], 6);
    test_flt(ecs_get(world, other, TextureFit)->wall_u, 3);

    ecs_fini(world);
    box_render_null_free(null);
}

/** A shape with DynamicTransform refits every frame, as its world scale follows its Scale. */
void Material_texture_mapping_fit_dynamic(void) {
    // materials/texture_mapping
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_add(world, e, DynamicTransform);
    ecs_set(world, e, Cylinder, {.length = 2, .radius = 0.5f, .smooth = true});
    ecs_set(world, e, Rgb, {200, 100, 50});
    ecs_set(world, e, TextureMapping, {.mode = MappingFit, .size = 1});
    mapping_frame(world);
    mapping_frame(world);
    test_flt(ecs_get(world, e, TextureFit)->wall_v, 2);

    Scale *s = ecs_ensure(world, e, Scale);
    s->x = 1;
    s->y = 4;
    s->z = 1;
    mapping_frame(world);
    mapping_frame(world);
    test_flt(ecs_get(world, e, TextureFit)->wall_v, 8);
    test_flt(ecs_get(world, e, TextureFit)->wall_u, 3);

    ecs_fini(world);
    box_render_null_free(null);
}

/** The instances of a prefab refit when the size of the MappingFit they inherit changes. */
void Material_texture_mapping_fit_prefab_mapping(void) {
    // materials/texture_mapping
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, prefab, Rgb, {200, 100, 50});
    ecs_set(world, prefab, TextureMapping, {.mode = MappingFit, .size = 1});
    ecs_entity_t a = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, a, Position, {0, 0, 0});
    ecs_set(world, a, Cylinder, {.length = 4, .radius = 0.5f, .smooth = true});
    ecs_entity_t b = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, b, Position, {4, 0, 0});
    ecs_set(world, b, Cylinder, {.length = 8, .radius = 0.5f, .smooth = true});
    mapping_frame(world);
    mapping_frame(world);
    test_flt(ecs_get(world, a, TextureFit)->wall_v, 4);
    test_flt(ecs_get(world, b, TextureFit)->wall_v, 8);

    ecs_set(world, prefab, TextureMapping, {.mode = MappingFit, .size = 2});
    mapping_frame(world);
    test_flt(ecs_get(world, a, TextureFit)->wall_v, 2);
    test_flt(ecs_get(world, b, TextureFit)->wall_v, 4);
    test_flt(mapping_record(world, b)->uv[1], 4);

    ecs_set(world, prefab, TextureMapping, {.mode = MappingObject, .size = 2});
    mapping_frame(world);
    test_assert(!ecs_has(world, a, TextureFit));
    test_assert(!ecs_has(world, b, TextureFit));

    ecs_fini(world);
    box_render_null_free(null);
}

/** A shape that loses its round shape for a Box loses its TextureFit, as the shader then fits
 * its bounds. */
void Material_texture_mapping_fit_shape_removed(void) {
    // materials/texture_mapping
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, Cylinder, {.length = 2, .radius = 0.5f, .smooth = true});
    ecs_set(world, e, Rgb, {200, 100, 50});
    ecs_set(world, e, TextureMapping, {.mode = MappingFit, .size = 1});
    mapping_frame(world);
    mapping_frame(world);
    test_assert(ecs_has(world, e, TextureFit));

    ecs_remove(world, e, Cylinder);
    ecs_set(world, e, Box, {1, 1, 1});
    mapping_frame(world);
    mapping_frame(world);
    test_assert(!ecs_has(world, e, TextureFit));
    test_uint(mapping_record(world, e)->mapping, BOX_RENDER_MAPPING_FIT);

    ecs_fini(world);
    box_render_null_free(null);
}

/** With TextureLengths a MappingObject packs as MappingUv with the UV scale over its size, so
 * UVs that are lengths repeat every size units; without one it packs as before. */
void Material_texture_mapping_lengths_pack(void) {
    // materials/texture_mapping
    box_render_material_t record, plain;
    box_draws_material_pack(&plain, &(box_draw_material_t){ .fade = 1 });

    TextureMapping object = { .mode = MappingObject, .size = 2.5f, .blend = 0.5f };
    box_draws_material_pack(&record, &(box_draw_material_t){
        .mapping = &object, .lengths = true, .fade = 1 });
    test_uint(record.mapping, MappingUv);
    test_flt(record.mapping_size, 0);
    test_flt(record.uv[0], 0.4f);
    test_flt(record.uv[1], 0.4f);
    record.uv[0] = 1;
    record.uv[1] = 1;
    test_assert(!ecs_os_memcmp_t(&record, &plain, box_render_material_t));

    TextureTransform tt = { .scale_x = 2, .scale_y = 4, .offset_x = 0.5f, .offset_y = 0.25f };
    TextureMapping zero = { .mode = MappingObject, .size = 0 };
    box_draws_material_pack(&record, &(box_draw_material_t){
        .mapping = &zero, .uv = &tt, .lengths = true, .fade = 1 });
    test_uint(record.mapping, MappingUv);
    test_flt(record.uv[0], 2);
    test_flt(record.uv[1], 4);
    test_flt(record.uv[2], 0.5f);
    test_flt(record.uv[3], 0.25f);

    box_draws_material_pack(&record, &(box_draw_material_t){
        .mapping = &object, .uv = &tt, .lengths = true, .fade = 1 });
    test_flt(record.uv[0], 0.8f);
    test_flt(record.uv[1], 1.6f);
    test_flt(record.uv[2], 0.5f);
    test_flt(record.uv[3], 0.25f);

    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &object, .fade = 1 });
    test_uint(record.mapping & 0xff, MappingObject);
    test_flt(record.mapping_size, 2.5f);
    test_flt(record.uv[0], 1);
}

/** A Roof that inherits a MappingObject gets TextureLengths and a material slot of its own whose
 * record maps its UVs over the size, a Box and a BeveledPrism share the slot of their prefab;
 * the Roof loses it with another mapping and gets it again with a MappingObject. */
void Material_texture_mapping_lengths_shapes(void) {
    // materials/texture_mapping
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    test_assert(ecs_script_run(world, "lengths",
        "using box.transform\n"
        "using box.geometry\n"
        "using box.material\n"
        "prefab base {\n"
        "  Rgb: {200, 100, 50}\n"
        "  texture.Mapping: {mode: MappingObject, size: 2}\n"
        "}\n"
        "box : base { Box: {3, 2, 1} }\n"
        "prism : base {\n"
        "  Position: {4, 0, 0}\n"
        "  BeveledPrism: {footprint: [{-1, -1}, {1, -1}, {0, 1}], depth: 2}\n"
        "}\n"
        "roof : base {\n"
        "  Position: {8, 0, 0}\n"
        "  Roof: {footprint: [{-2, 2}, {2, 2}, {2, -2}, {-2, -2}]}\n"
        "}\n", NULL) == 0);
    ecs_entity_t prefab = ecs_lookup(world, "base");
    ecs_entity_t box = ecs_lookup(world, "box");
    ecs_entity_t prism = ecs_lookup(world, "prism");
    ecs_entity_t roof = ecs_lookup(world, "roof");
    mapping_frame(world);
    mapping_frame(world);

    test_assert(!ecs_has_id(world, prefab, TextureLengths));
    test_assert(!ecs_has_id(world, box, TextureLengths));
    test_assert(!ecs_has_id(world, prism, TextureLengths));
    test_uint(ecs_get(world, box, MaterialId)->value, ecs_get(world, prefab, MaterialId)->value);
    test_uint(ecs_get(world, prism, MaterialId)->value,
        ecs_get(world, prefab, MaterialId)->value);
    test_uint(mapping_record(world, prism)->mapping, MappingObject);

    test_assert(ecs_owns_id(world, roof, TextureLengths));
    test_assert(ecs_get(world, roof, MaterialId)->value !=
        ecs_get(world, prefab, MaterialId)->value);
    const box_render_material_t *record = mapping_record(world, roof);
    test_uint(record->mapping, MappingUv);
    test_flt(record->uv[0], 0.5f);
    test_flt(record->uv[1], 0.5f);
    test_uint(record->color, 200u | (100u << 8) | (50u << 16));

    ecs_set(world, prefab, TextureMapping, {.mode = MappingWorld, .size = 2});
    mapping_frame(world);
    mapping_frame(world);
    test_assert(!ecs_has_id(world, roof, TextureLengths));
    record = mapping_record(world, roof);
    test_uint(record->mapping & 0xff, MappingWorld);
    test_flt(record->uv[0], 1);

    ecs_set(world, prefab, TextureMapping, {.mode = MappingObject, .size = 4});
    mapping_frame(world);
    mapping_frame(world);
    test_assert(ecs_owns_id(world, roof, TextureLengths));
    record = mapping_record(world, roof);
    test_uint(record->mapping, MappingUv);
    test_flt(record->uv[0], 0.25f);
    test_flt(record->uv[1], 0.25f);

    ecs_fini(world);
    box_render_null_free(null);
}

/** Materials that differ only in the mapping get different slots, an instance shares the slot of
 * its prefab with the mapping, and a change of the mapping reaches the record. */
void Material_texture_mapping_ids(void) {
    // materials/texture_mapping
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    TextureMapping uv = { .mode = MappingUv, .size = 1 };
    TextureMapping object = { .mode = MappingObject, .size = 1 };
    TextureMapping sized = { .mode = MappingObject, .size = 2 };
    ecs_entity_t a = mapping_box(world, 0, NULL);
    ecs_entity_t b = mapping_box(world, 1, &object);
    ecs_entity_t c = mapping_box(world, 2, &sized);
    ecs_entity_t d = mapping_box(world, 3, &uv);
    ecs_entity_t e = mapping_box(world, 4, &object);

    ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, prefab, Box, {1, 1, 1});
    ecs_set(world, prefab, TextureMapping, {.mode = MappingObject, .size = 4});
    ecs_entity_t instance = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, instance, Position, {5, 0, 0});
    mapping_frame(world);
    mapping_frame(world);

    uint32_t id_a = ecs_get(world, a, MaterialId)->value;
    uint32_t id_b = ecs_get(world, b, MaterialId)->value;
    uint32_t id_c = ecs_get(world, c, MaterialId)->value;
    uint32_t id_d = ecs_get(world, d, MaterialId)->value;
    uint32_t id_e = ecs_get(world, e, MaterialId)->value;
    test_assert(id_a != id_b);
    test_assert(id_a != id_c);
    test_assert(id_b != id_c);
    test_uint(id_d, id_a);
    test_uint(id_e, id_b);

    test_uint(mapping_record(world, a)->mapping, MappingUv);
    test_flt(mapping_record(world, a)->mapping_size, 0);
    test_uint(mapping_record(world, b)->mapping, MappingObject);
    test_flt(mapping_record(world, b)->mapping_size, 1);
    test_uint(mapping_record(world, c)->mapping, MappingObject);
    test_flt(mapping_record(world, c)->mapping_size, 2);
    test_uint(mapping_record(world, b)->color, 200u | (100u << 8) | (50u << 16));

    test_bool(ecs_owns(world, instance, TextureMapping), false);
    test_uint(ecs_get(world, instance, MaterialId)->value,
        ecs_get(world, prefab, MaterialId)->value);
    test_uint(mapping_record(world, instance)->mapping, MappingObject);
    test_flt(mapping_record(world, instance)->mapping_size, 4);

    ecs_set(world, prefab, TextureMapping, {.mode = MappingObject, .size = 8});
    ecs_set(world, c, TextureMapping, {.mode = MappingObject, .size = 1});
    mapping_frame(world);
    test_flt(mapping_record(world, instance)->mapping_size, 8);
    test_uint(ecs_get(world, c, MaterialId)->value, ecs_get(world, b, MaterialId)->value);

    ecs_remove(world, b, TextureMapping);
    mapping_frame(world);
    test_uint(ecs_get(world, b, MaterialId)->value, ecs_get(world, a, MaterialId)->value);
    test_uint(mapping_record(world, b)->mapping, MappingUv);

    ecs_fini(world);
    box_render_null_free(null);
}

/** The record holds MappingWorld with its size, and the blend of MappingWorld and MappingObject
 * as a unorm16 above the mode, clamped to 0..1, 0 when not finite; MappingUv drops the blend,
 * and a transition of another component encodes the record again with them. */
void Material_texture_mapping_world_pack(void) {
    // materials/texture_mapping_world
    box_render_material_t record, plain;
    ecs_os_memset_t(&record, 0x55, box_render_material_t);
    box_draws_material_pack(&record, &(box_draw_material_t){ .fade = 1 });
    plain = record;

    TextureMapping uv = { .mode = MappingUv, .size = 3, .blend = 0.5f };
    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &uv, .fade = 1 });
    test_assert(!ecs_os_memcmp_t(&record, &plain, box_render_material_t));

    TextureMapping world = { .mode = MappingWorld, .size = 2 };
    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &world, .fade = 1 });
    test_uint(record.mapping, MappingWorld);
    test_flt(record.mapping_size, 2);
    record.mapping = 0;
    record.mapping_size = 0;
    test_assert(!ecs_os_memcmp_t(&record, &plain, box_render_material_t));

    TextureMapping zero = { .mode = MappingWorld, .size = 0 };
    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &zero, .fade = 1 });
    test_uint(record.mapping, MappingWorld);
    test_flt(record.mapping_size, 1);

    TextureMapping half = { .mode = MappingWorld, .size = 2, .blend = 0.5f };
    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &half, .fade = 1 });
    test_uint(record.mapping & 0xffffu, MappingWorld);
    test_uint(record.mapping >> 16, 32768);
    test_flt(record.mapping_size, 2);

    TextureMapping object = { .mode = MappingObject, .size = 2, .blend = 0.25f };
    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &object, .fade = 1 });
    test_uint(record.mapping & 0xffffu, MappingObject);
    test_uint(record.mapping >> 16, 16384);

    TextureMapping full = { .mode = MappingWorld, .blend = 1, .size = 1 };
    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &full, .fade = 1 });
    test_uint(record.mapping, MappingWorld | (65535u << 16));

    TextureMapping above = { .mode = MappingWorld, .blend = 4, .size = 1 };
    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &above, .fade = 1 });
    test_uint(record.mapping, MappingWorld | (65535u << 16));

    TextureMapping below = { .mode = MappingWorld, .blend = -1, .size = 1 };
    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &below, .fade = 1 });
    test_uint(record.mapping, MappingWorld);

    TextureMapping nan = { .mode = MappingWorld, .blend = NAN, .size = 1 };
    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &nan, .fade = 1 });
    test_uint(record.mapping, MappingWorld);

    TextureTransform tt = { .scale_x = 2, .scale_y = 3, .offset_x = 0.5f, .offset_y = 0.25f };
    box_draws_material_pack(&record, &(box_draw_material_t){
        .mapping = &half, .uv = &tt, .fade = 1 });
    test_uint(record.mapping & 0xffffu, MappingWorld);
    test_flt(record.uv[0], 2);
    test_flt(record.uv[1], 3);
    test_flt(record.uv[2], 0.5f);
    test_flt(record.uv[3], 0.25f);

    box_draw_transition_material_t target;
    box_render_material_t encoded;
    box_draws_transition_target(&target, &(box_draw_material_t){
        .mapping = &half, .uv = &tt, .fade = 1 }, BOX_DRAW_TRANSITION_TABLE);
    box_draws_transition_encode(&target, &encoded);
    test_assert(!ecs_os_memcmp_t(&encoded, &record, box_render_material_t));
}

/** Materials that differ only in the mapping mode or the blend get different slots, equal ones
 * share a slot, an instance shares the slot of its prefab, and a change of the blend reaches the
 * record. */
void Material_texture_mapping_world_ids(void) {
    // materials/texture_mapping_world
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    TextureMapping object = { .mode = MappingObject, .size = 1 };
    TextureMapping world_mapped = { .mode = MappingWorld, .size = 1 };
    TextureMapping blended = { .mode = MappingWorld, .size = 1, .blend = 0.5f };
    TextureMapping object_blended = { .mode = MappingObject, .size = 1, .blend = 0.5f };
    TextureMapping uv_blended = { .mode = MappingUv, .size = 1, .blend = 0.5f };
    ecs_entity_t a = mapping_box(world, 0, NULL);
    ecs_entity_t b = mapping_box(world, 1, &object);
    ecs_entity_t c = mapping_box(world, 2, &world_mapped);
    ecs_entity_t d = mapping_box(world, 3, &blended);
    ecs_entity_t e = mapping_box(world, 4, &object_blended);
    ecs_entity_t f = mapping_box(world, 5, &uv_blended);
    ecs_entity_t g = mapping_box(world, 6, &blended);

    ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, prefab, Box, {1, 1, 1});
    ecs_set(world, prefab, TextureMapping, {.mode = MappingWorld, .size = 4, .blend = 0.25f});
    ecs_entity_t instance = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, instance, Position, {7, 0, 0});
    mapping_frame(world);
    mapping_frame(world);

    uint32_t id_a = ecs_get(world, a, MaterialId)->value;
    uint32_t id_b = ecs_get(world, b, MaterialId)->value;
    uint32_t id_c = ecs_get(world, c, MaterialId)->value;
    uint32_t id_d = ecs_get(world, d, MaterialId)->value;
    uint32_t id_e = ecs_get(world, e, MaterialId)->value;
    uint32_t id_f = ecs_get(world, f, MaterialId)->value;
    uint32_t id_g = ecs_get(world, g, MaterialId)->value;
    test_assert(id_c != id_a);
    test_assert(id_c != id_b);
    test_assert(id_d != id_c);
    test_assert(id_e != id_b);
    test_assert(id_e != id_d);
    test_uint(id_f, id_a);
    test_uint(id_g, id_d);

    test_uint(mapping_record(world, c)->mapping, MappingWorld);
    test_flt(mapping_record(world, c)->mapping_size, 1);
    test_uint(mapping_record(world, d)->mapping, MappingWorld | (32768u << 16));
    test_uint(mapping_record(world, e)->mapping, MappingObject | (32768u << 16));
    test_uint(mapping_record(world, f)->mapping, MappingUv);
    test_uint(mapping_record(world, c)->color, 200u | (100u << 8) | (50u << 16));

    test_uint(ecs_get(world, instance, MaterialId)->value,
        ecs_get(world, prefab, MaterialId)->value);
    test_uint(mapping_record(world, instance)->mapping, MappingWorld | (16384u << 16));
    test_flt(mapping_record(world, instance)->mapping_size, 4);

    ecs_set(world, prefab, TextureMapping, {.mode = MappingWorld, .size = 4, .blend = 1});
    ecs_set(world, d, TextureMapping, {.mode = MappingWorld, .size = 1});
    mapping_frame(world);
    test_uint(mapping_record(world, instance)->mapping, MappingWorld | (65535u << 16));
    test_uint(ecs_get(world, d, MaterialId)->value, ecs_get(world, c, MaterialId)->value);

    ecs_set(world, c, TextureMapping, {.mode = MappingObject, .size = 1});
    mapping_frame(world);
    test_uint(ecs_get(world, c, MaterialId)->value, ecs_get(world, b, MaterialId)->value);
    test_uint(mapping_record(world, c)->mapping, MappingObject);

    ecs_fini(world);
    box_render_null_free(null);
}

/** MappingFrame parses from a script, and its record holds the mode with its size and blend as
 * the other projected mappings do. */
void Material_texture_mapping_frame_pack(void) {
    // materials/texture_mapping_frame
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "texture_mapping_frame",
        "using box.material\n"
        "hull { texture.Frame\n texture.Mapping: {mode: MappingFrame, size: 2, blend: 0.5} }\n",
        NULL) == 0);
    ecs_entity_t hull = ecs_lookup(world, "hull");
    test_assert(ecs_has_id(world, hull, TextureFrame));
    const TextureMapping *m = ecs_get(world, hull, TextureMapping);
    test_assert(m != NULL);
    test_int(m->mode, MappingFrame);
    test_flt(m->size, 2);
    test_flt(m->blend, 0.5f);
    ecs_fini(world);

    box_render_material_t record;
    TextureMapping frame = { .mode = MappingFrame, .size = 2, .blend = 0.5f };
    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &frame, .fade = 1 });
    test_uint(record.mapping & 0xffffu, MappingFrame);
    test_uint(record.mapping >> 16, 32768);
    test_flt(record.mapping_size, 2);

    TextureMapping zero = { .mode = MappingFrame, .size = 0 };
    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &zero, .fade = 1 });
    test_uint(record.mapping, MappingFrame);
    test_flt(record.mapping_size, 1);
}

/** A MappingScreen material packs its own mode, not the enum value, which is a MappingFit code,
 * and drops the size and the blend. */
void Material_texture_mapping_screen_pack(void) {
    box_render_material_t record;
    TextureMapping screen = { .mode = MappingScreen, .size = 3, .blend = 0.5f };

    box_draws_material_pack(&record, &(box_draw_material_t){ .mapping = &screen, .fade = 1 });

    test_assert(MappingScreen != BOX_RENDER_MAPPING_SCREEN);
    test_uint(record.mapping, BOX_RENDER_MAPPING_SCREEN);
    test_flt(record.mapping_size, 0);
}

/** The frame of a shape is the shape itself when it has TextureFrame, else its nearest ancestor
 * with it, and 0 without one. */
void Material_texture_mapping_frame_of(void) {
    // materials/texture_mapping_frame
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t loose = ecs_new(world);
    test_uint(box_render_texture_frame(world, loose), 0);

    ecs_entity_t outer = ecs_new(world);
    ecs_add(world, outer, TextureFrame);
    ecs_entity_t middle = ecs_new_w_pair(world, EcsChildOf, outer);
    ecs_entity_t inner = ecs_new_w_pair(world, EcsChildOf, middle);
    ecs_add(world, inner, TextureFrame);
    ecs_entity_t leaf = ecs_new_w_pair(world, EcsChildOf, inner);
    ecs_entity_t side = ecs_new_w_pair(world, EcsChildOf, middle);

    test_uint(box_render_texture_frame(world, outer), outer);
    test_uint(box_render_texture_frame(world, inner), inner);
    test_uint(box_render_texture_frame(world, middle), outer);
    test_uint(box_render_texture_frame(world, side), outer);
    test_uint(box_render_texture_frame(world, leaf), inner);
    test_uint(box_render_texture_frame(world, loose), 0);

    ecs_remove(world, inner, TextureFrame);
    test_uint(box_render_texture_frame(world, leaf), outer);

    ecs_fini(world);
}

/** The relative transform is the inverse of the frame, its scale included, times the model
 * matrix: the identity frame keeps the model matrix, and a moved, turned and scaled frame divides
 * the position and the scale of the instance by the frame scale. */
void Material_texture_mapping_frame_transform(void) {
    // materials/texture_mapping_frame
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    box_render_draws_t *d = box_draws_state(world);
    test_assert(d != NULL);
    box_render_transform_t model = {
        {{2, 0, 0, 5}, {0, 3, 0, 6}, {0, 0, 4, 7}},
        {0, 0, 0, 1}
    };
    box_render_transform_t out;
    box_draw_frame_src_t src = { .mode = MappingFrame };
    box_draws_frame_record(world, d, &src, &out, &model);
    test_assert(!ecs_os_memcmp_t(&out, &model, box_render_transform_t));

    /* A frame at (1, 2, 3), turned by 90 degrees around z (x to y) and scaled by 2 */
    WorldTransform frame = {.position = {1, 2, 3}, .basis = {{0, 2, 0}, {-2, 0, 0}, {0, 0, 2}}};
    src.frame = ecs_new(world);
    ecs_set_ptr(world, src.frame, WorldTransform, &frame);
    box_draws_frame_record(world, d, &src, &out, &model);

    /* The instance origin (5, 6, 7) is (4, 4, 4) from the frame, (4, -4, 4) in its axes,
     * (2, -2, 2) in its units */
    test_flt(out.rows[0][3], 2);
    test_flt(out.rows[1][3], -2);
    test_flt(out.rows[2][3], 2);

    /* The model x axis (2, 0, 0) is -y of the frame, its y axis (0, 3, 0) +x, each half as
     * long in the units of the frame */
    test_flt(out.rows[0][0], 0);
    test_flt(out.rows[1][0], -1);
    test_flt(out.rows[2][0], 0);
    test_flt(out.rows[0][1], 1.5f);
    test_flt(out.rows[1][1], 0);
    test_flt(out.rows[2][1], 0);
    test_flt(out.rows[2][2], 2);

    /* A flat frame keeps the model matrix */
    WorldTransform flat = {.position = {1, 2, 3}, .basis = {{1, 0, 0}, {0, 0, 0}, {0, 0, 1}}};
    src.frame = ecs_new(world);
    ecs_set_ptr(world, src.frame, WorldTransform, &flat);
    box_draws_frame_record(world, d, &src, &out, &model);
    test_assert(!ecs_os_memcmp_t(&out, &model, box_render_transform_t));

    ecs_fini(world);
    box_render_null_free(null);
}

/** Find the batch and slot of a drawn shape.
 *
 * @param world The world
 * @param e The shape
 * @param slot Receives its slot
 * @return Its batch
 */
static box_draw_batch_t* frame_batch_of(
    ecs_world_t *world,
    ecs_entity_t e,
    int32_t *slot)
{
    box_render_draws_t *d = box_draws_state(world);
    const DrawSlot *ds = ecs_get(world, e, DrawSlot);
    test_assert(d != NULL);
    test_assert(ds != NULL && ds->batch >= 0);
    *slot = ds->slot;

    return box_draws_batch(d, ds->batch);
}

/** Check that the frame record of a shape holds an expected relative translation and the
 * diagonal of its scale.
 *
 * @param world The world
 * @param e The shape
 * @param x The expected x of the translation relative to its frame
 * @param y The expected y
 * @param z The expected z
 * @param scale The scale of the frame the diagonal holds on top of the ShapeMesh scale, 1 for
 * none
 */
static void frame_record_check(
    ecs_world_t *world,
    ecs_entity_t e,
    float x,
    float y,
    float z,
    float scale)
{
    int32_t slot;
    box_draw_batch_t *b = frame_batch_of(world, e, &slot);
    const box_render_transform_t *rec = box_draws_slot_frame(b, slot);
    const ShapeMesh *shape = ecs_get(world, e, ShapeMesh);
    test_assert(rec != NULL);
    test_assert(fabsf(rec->rows[0][3] - x) < 1e-4f);
    test_assert(fabsf(rec->rows[1][3] - y) < 1e-4f);
    test_assert(fabsf(rec->rows[2][3] - z) < 1e-4f);
    for (int32_t k = 0; k < 3; k ++) {
        test_assert(fabsf(rec->rows[k][k] - scale * shape->scale[k]) < 1e-4f);
    }
}

/** A MappingFrame shape gets the frame stream with its transform relative to its frame, its
 * own TextureFrame, the nearest of two frames above it or none (its model matrix); the frame of
 * a moved, turned and scaled parent leaves the transform in the local units of the frame. */
void Material_texture_mapping_frame_record(void) {
    // materials/texture_mapping_frame
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    TextureMapping frame_mapping = { .mode = MappingFrame, .size = 1 };

    ecs_entity_t outer = ecs_new(world);
    ecs_add(world, outer, TextureFrame);
    ecs_set(world, outer, Position, {2, 1, -3});
    ecs_set(world, outer, Rotation, {0, 1.5707963f, 0});
    ecs_entity_t inner = ecs_new_w_pair(world, EcsChildOf, outer);
    ecs_add(world, inner, TextureFrame);
    ecs_set(world, inner, Position, {0, 4, 0});
    ecs_set(world, inner, Rotation, {0.3f, 0, 0.2f});
    ecs_set(world, inner, Scale, {2, 2, 2});

    ecs_entity_t in_outer = ecs_new_w_pair(world, EcsChildOf, outer);
    ecs_set(world, in_outer, Position, {1, 0, 0});
    ecs_set(world, in_outer, Box, {1, 2, 3});
    ecs_set_ptr(world, in_outer, TextureMapping, &frame_mapping);

    ecs_entity_t in_inner = ecs_new_w_pair(world, EcsChildOf, inner);
    ecs_set(world, in_inner, Position, {1, 0, 0});
    ecs_set(world, in_inner, Box, {1, 2, 3});
    ecs_set_ptr(world, in_inner, TextureMapping, &frame_mapping);

    ecs_entity_t own = ecs_new(world);
    ecs_add(world, own, TextureFrame);
    ecs_set(world, own, Position, {-4, 0, 0});
    ecs_set(world, own, Rotation, {0, 0.5f, 0});
    ecs_set(world, own, Box, {1, 2, 3});
    ecs_set_ptr(world, own, TextureMapping, &frame_mapping);

    ecs_entity_t loose = mapping_box(world, 6, &frame_mapping);
    mapping_frame(world);

    frame_record_check(world, in_outer, 1, 0, 0, 1);
    frame_record_check(world, in_inner, 1, 0, 0, 1);
    frame_record_check(world, own, 0, 0, 0, 1);

    int32_t slot;
    box_draw_batch_t *b = frame_batch_of(world, loose, &slot);
    test_assert(b->key.frame);
    test_assert(!ecs_os_memcmp_t(box_draws_slot_frame(b, slot),
        box_draws_slot_transform(b, slot), box_render_transform_t));

    /* Moving the frame keeps the record */
    ecs_set(world, outer, Position, {-7, 3, 2});
    ecs_set(world, outer, Rotation, {0.4f, -1, 0.1f});
    mapping_frame(world);
    frame_record_check(world, in_outer, 1, 0, 0, 1);
    frame_record_check(world, in_inner, 1, 0, 0, 1);

    ecs_fini(world);
    box_render_null_free(null);
}

/** Materials without MappingFrame stay out of the frame store, as MappingObject without a
 * TextureFrame does: their batches have no frame stream and no page has a frame buffer, until a
 * MappingFrame shape comes. */
void Material_texture_mapping_frame_no_stream(void) {
    // materials/texture_mapping_frame
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    box_render_draws_t *d = box_draws_state(world);
    TextureMapping world_mapping = { .mode = MappingWorld, .size = 1 };
    TextureMapping object_mapping = { .mode = MappingObject, .size = 1 };
    TextureMapping frame_mapping = { .mode = MappingFrame, .size = 1 };

    ecs_entity_t parent = ecs_new(world);
    ecs_add(world, parent, TextureFrame);
    ecs_entity_t a = mapping_box(world, 0, NULL);
    ecs_entity_t b = mapping_box(world, 1, &world_mapping);
    ecs_entity_t c = mapping_box(world, 2, &object_mapping);
    ecs_add_pair(world, b, EcsChildOf, parent);
    mapping_frame(world);

    ecs_entity_t shapes[3] = { a, b, c };
    for (int32_t i = 0; i < 3; i ++) {
        int32_t slot;
        box_draw_batch_t *batch = frame_batch_of(world, shapes[i], &slot);
        test_assert(!batch->key.frame);
        test_assert(box_draws_slot_frame(batch, slot) == NULL);
        test_int(ecs_vec_count(&batch->streams[BOX_RENDER_STREAM_FRAME]), 0);
        test_assert(box_draws_batch_store(d, batch) != &d->stores[BOX_DRAWS_STORE_FRAME]);
        test_uint(box_draws_batch_kinds(batch) & BOX_DRAW_FRAME, 0);
    }

    box_render_draws_stats_t stats;
    box_render_draws_stats(world, &stats);
    test_int(stats.page_frame_bytes, 0);
    test_int(stats.frame_bytes, 0);
    test_int(d->stores[BOX_DRAWS_STORE_FRAME].alive, 0);

    ecs_set_ptr(world, c, TextureMapping, &frame_mapping);
    mapping_frame(world);
    int32_t slot;
    box_draw_batch_t *batch = frame_batch_of(world, c, &slot);
    test_assert(batch->key.frame);
    test_assert(box_draws_batch_store(d, batch) == &d->stores[BOX_DRAWS_STORE_FRAME]);
    test_uint(box_draws_batch_kinds(batch), BOX_DRAW_BOTH | BOX_DRAW_FRAME);
    test_assert(box_draws_slot_frame(batch, slot) != NULL);
    test_assert(box_draws_slot_surface(batch, slot) == NULL);
    box_render_draws_stats(world, &stats);
    test_assert(stats.page_frame_bytes > 0);
    test_int(stats.page_surface_bytes, 0);

    /* A parametric surface under the frame takes the store with both streams */
    ecs_entity_t torus = ecs_new(world);
    ecs_add_pair(world, torus, EcsChildOf, parent);
    ecs_set(world, torus, Position, {3, 0, 0});
    ecs_set(world, torus, TorusShell, {
        .radius = 1, .tube = 0.25f,
        .ring_start = 0, .ring_end = 2 * (float)GLM_PI,
        .tube_start = 0, .tube_end = 2 * (float)GLM_PI });
    ecs_set_ptr(world, torus, TextureMapping, &frame_mapping);
    mapping_frame(world);
    batch = frame_batch_of(world, torus, &slot);
    test_assert(batch->key.frame && batch->key.surface);
    test_assert(box_draws_batch_store(d, batch) == &d->stores[BOX_DRAWS_STORE_FRAME_SURFACE]);
    test_uint(box_draws_batch_kinds(batch), BOX_DRAW_ALL);
    test_assert(box_draws_slot_surface(batch, slot) != NULL);

    ecs_fini(world);
    box_render_null_free(null);
}

/** Adding or removing TextureFrame writes the frame record of the shapes below it, and so does
 * reparenting a shape under another frame. */
void Material_texture_mapping_frame_updates(void) {
    // materials/texture_mapping_frame
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    TextureMapping frame_mapping = { .mode = MappingFrame, .size = 1 };

    ecs_entity_t first = ecs_new(world);
    ecs_set(world, first, Position, {3, 0, 0});
    ecs_entity_t second = ecs_new(world);
    ecs_set(world, second, Position, {0, 0, -5});
    ecs_add(world, second, TextureFrame);
    ecs_entity_t shape = ecs_new_w_pair(world, EcsChildOf, first);
    ecs_set(world, shape, Position, {1, 2, 0});
    ecs_set(world, shape, Box, {1, 1, 1});
    ecs_set_ptr(world, shape, TextureMapping, &frame_mapping);
    mapping_frame(world);

    /* No frame: the world position */
    frame_record_check(world, shape, 4, 2, 0, 1);

    ecs_add(world, first, TextureFrame);
    mapping_frame(world);
    frame_record_check(world, shape, 1, 2, 0, 1);

    ecs_remove(world, first, TextureFrame);
    mapping_frame(world);
    frame_record_check(world, shape, 4, 2, 0, 1);

    ecs_add(world, first, TextureFrame);
    mapping_frame(world);
    frame_record_check(world, shape, 1, 2, 0, 1);

    /* Reparented under the second frame, its Position is relative to it */
    ecs_add_pair(world, shape, EcsChildOf, second);
    mapping_frame(world);
    frame_record_check(world, shape, 1, 2, 0, 1);
    ecs_set(world, shape, Position, {0, 1, 2});
    mapping_frame(world);
    frame_record_check(world, shape, 0, 1, 2, 1);

    /* The shape becomes its own frame */
    ecs_add(world, shape, TextureFrame);
    mapping_frame(world);
    frame_record_check(world, shape, 0, 0, 0, 1);

    ecs_fini(world);
    box_render_null_free(null);
}

/** A frame scaled uniformly by 10 divides the relative transform by 10: the texture of a shape
 * of 10 units covers what one unit covered without the scale. */
void Material_texture_mapping_frame_scaled(void) {
    // materials/texture_mapping_frame
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    box_render_draws_t *d = box_draws_state(world);
    test_assert(d != NULL);
    box_render_transform_t model = {
        {{10, 0, 0, 20}, {0, 20, 0, 30}, {0, 0, 30, 40}},
        {0, 0, 0, 1}
    };
    box_render_transform_t out;
    box_draw_frame_src_t src = { .mode = MappingFrame };

    /* A frame at (10, 10, 10) scaled by 10 */
    WorldTransform frame = {.position = {10, 10, 10}, .basis = {{10, 0, 0}, {0, 10, 0}, {0, 0, 10}}};
    src.frame = ecs_new(world);
    ecs_set_ptr(world, src.frame, WorldTransform, &frame);
    box_draws_frame_record(world, d, &src, &out, &model);
    test_flt(out.rows[0][3], 1);
    test_flt(out.rows[1][3], 2);
    test_flt(out.rows[2][3], 3);
    test_flt(out.rows[0][0], 1);
    test_flt(out.rows[1][1], 2);
    test_flt(out.rows[2][2], 3);
    test_flt(out.rows[0][1], 0);
    test_flt(out.rows[1][0], 0);

    /* A frame of scale 1 keeps world units */
    WorldTransform unit = {.position = {10, 10, 10}, .basis = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    src.frame = ecs_new(world);
    ecs_set_ptr(world, src.frame, WorldTransform, &unit);
    box_draws_frame_record(world, d, &src, &out, &model);
    test_flt(out.rows[0][3], 10);
    test_flt(out.rows[1][3], 20);
    test_flt(out.rows[2][3], 30);
    test_flt(out.rows[0][0], 10);
    test_flt(out.rows[1][1], 20);
    test_flt(out.rows[2][2], 30);

    ecs_fini(world);
    box_render_null_free(null);
}

/** Under a frame scaled by 10 a MappingFrame shape gets the record it has under a frame of
 * scale 1, and a scale between the frame and the shape stays in the record, so a stretched plate
 * keeps its texel density. */
void Material_texture_mapping_frame_scaled_record(void) {
    // materials/texture_mapping_frame
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    TextureMapping frame_mapping = { .mode = MappingFrame, .size = 1 };

    ecs_entity_t root = ecs_new(world);
    ecs_add(world, root, TextureFrame);
    ecs_set(world, root, Position, {5, 0, 0});
    ecs_set(world, root, Rotation, {0, 0.7f, 0});
    ecs_set(world, root, Scale, {10, 10, 10});

    ecs_entity_t plate = ecs_new_w_pair(world, EcsChildOf, root);
    ecs_set(world, plate, Position, {1, 2, 0});
    ecs_set(world, plate, Box, {1, 2, 3});
    ecs_set_ptr(world, plate, TextureMapping, &frame_mapping);

    ecs_entity_t stretch = ecs_new_w_pair(world, EcsChildOf, root);
    ecs_set(world, stretch, Position, {0, 0, 1});
    ecs_set(world, stretch, Scale, {2, 1, 3});
    ecs_entity_t stretched = ecs_new_w_pair(world, EcsChildOf, stretch);
    ecs_set(world, stretched, Position, {1, 1, 1});
    ecs_set(world, stretched, Box, {1, 2, 3});
    ecs_set_ptr(world, stretched, TextureMapping, &frame_mapping);
    mapping_frame(world);

    /* In the local units of the root, as with a root of scale 1 */
    frame_record_check(world, plate, 1, 2, 0, 1);

    /* The scale between the frame and the shape counts */
    int32_t slot;
    box_draw_batch_t *b = frame_batch_of(world, stretched, &slot);
    const box_render_transform_t *rec = box_draws_slot_frame(b, slot);
    const ShapeMesh *shape = ecs_get(world, stretched, ShapeMesh);
    test_assert(rec != NULL);
    test_assert(fabsf(rec->rows[0][3] - 2) < 1e-4f);
    test_assert(fabsf(rec->rows[1][3] - 1) < 1e-4f);
    test_assert(fabsf(rec->rows[2][3] - 4) < 1e-4f);
    test_assert(fabsf(rec->rows[0][0] - 2 * shape->scale[0]) < 1e-4f);
    test_assert(fabsf(rec->rows[1][1] - 1 * shape->scale[1]) < 1e-4f);
    test_assert(fabsf(rec->rows[2][2] - 3 * shape->scale[2]) < 1e-4f);

    /* Scaling the root again keeps the records */
    ecs_set(world, root, Scale, {4, 4, 4});
    mapping_frame(world);
    frame_record_check(world, plate, 1, 2, 0, 1);

    ecs_fini(world);
    box_render_null_free(null);
}

/** A MappingObject shape under a TextureFrame gets the frame stream with its model matrix over
 * the uniform world scale of the frame, so the shader measures its scale relative to the frame;
 * one without a frame stays out of the frame store and keeps its world scale. */
void Material_texture_mapping_object_frame(void) {
    // materials/texture_mapping_frame
    box_render_null_t *null;
    ecs_world_t *world = mapping_world(&null);
    box_render_draws_t *d = box_draws_state(world);
    TextureMapping object_mapping = { .mode = MappingObject, .size = 1 };

    ecs_entity_t root = ecs_new(world);
    ecs_add(world, root, TextureFrame);
    ecs_set(world, root, Position, {3, 0, 0});
    ecs_set(world, root, Scale, {10, 10, 10});

    ecs_entity_t ring = ecs_new_w_pair(world, EcsChildOf, root);
    ecs_set(world, ring, Position, {1, 0, 0});
    ecs_set(world, ring, Rotation, {0.5f, 0, 0});
    ecs_set(world, ring, Scale, {1, 2, 1});
    ecs_set(world, ring, Box, {1, 2, 3});
    ecs_set_ptr(world, ring, TextureMapping, &object_mapping);

    ecs_entity_t loose = mapping_box(world, 0, &object_mapping);
    ecs_set(world, loose, Scale, {10, 10, 10});
    mapping_frame(world);

    /* Under the frame: the model matrix over 10, its column lengths the scale relative to the
     * frame */
    int32_t slot;
    box_draw_batch_t *b = frame_batch_of(world, ring, &slot);
    test_assert(b->key.frame);
    test_assert(box_draws_batch_store(d, b) == &d->stores[BOX_DRAWS_STORE_FRAME]);
    const box_render_transform_t *rec = box_draws_slot_frame(b, slot);
    const box_render_transform_t *model = box_draws_slot_transform(b, slot);
    const ShapeMesh *shape = ecs_get(world, ring, ShapeMesh);
    test_assert(rec != NULL);
    float rel[3] = { 1, 2, 1 };
    for (int32_t c = 0; c < 3; c ++) {
        float length = 0;
        for (int32_t r = 0; r < 3; r ++) {
            test_assert(fabsf(rec->rows[r][c] - model->rows[r][c] / 10) < 1e-4f);
            length += rec->rows[r][c] * rec->rows[r][c];
        }

        test_assert(fabsf(sqrtf(length) - rel[c] * shape->scale[c]) < 1e-3f);
    }

    /* Without a frame: no frame stream, the shader takes the world scale */
    b = frame_batch_of(world, loose, &slot);
    test_assert(!b->key.frame);
    test_assert(box_draws_slot_frame(b, slot) == NULL);
    test_assert(box_draws_batch_store(d, b) != &d->stores[BOX_DRAWS_STORE_FRAME]);

    /* A non uniform frame divides by the cube root of its volume scale */
    ecs_set(world, root, Scale, {2, 4, 8});
    mapping_frame(world);
    b = frame_batch_of(world, ring, &slot);
    rec = box_draws_slot_frame(b, slot);
    model = box_draws_slot_transform(b, slot);
    test_assert(rec != NULL);
    for (int32_t r = 0; r < 3; r ++) {
        for (int32_t c = 0; c < 4; c ++) {
            float expect = c == 3 ? model->rows[r][c] : model->rows[r][c] / 4;
            test_assert(fabsf(rec->rows[r][c] - expect) < 1e-3f);
        }
    }

    /* Losing the frame leaves the frame store, getting it back joins it again */
    ecs_remove(world, root, TextureFrame);
    mapping_frame(world);
    b = frame_batch_of(world, ring, &slot);
    test_assert(!b->key.frame);
    test_assert(box_draws_slot_frame(b, slot) == NULL);

    ecs_add(world, root, TextureFrame);
    mapping_frame(world);
    b = frame_batch_of(world, ring, &slot);
    test_assert(b->key.frame);
    test_assert(box_draws_slot_frame(b, slot) != NULL);

    ecs_fini(world);
    box_render_null_free(null);
}

/** RGB PNG of 4 by 2 pixels, an image a layer of a TextureBlend samples */
#define BLEND_RGB_PNG "test/assets/textures/rgb.png"

/** Grayscale PNG of 4 by 2 pixels, another image of a layer */
#define BLEND_GRAY_PNG "test/assets/textures/gray.png"

/** RGB mask PNG, the mask of a TextureBlend */
#define BLEND_MASK_PNG "test/assets/textures/mask_rgb.png"

/** Create a headless world with a null backend and a view, whose texture loads complete.
 *
 * @param null Receives the backend
 * @return The world
 */
static ecs_world_t* blend_world(
    box_render_null_t **null)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(*null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 10});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});

    return world;
}

/** Create a texture entity that loads an image of the test assets.
 *
 * @param world The world
 * @param path The image, from the repository root
 * @return The texture entity
 */
static ecs_entity_t blend_texture(
    ecs_world_t *world,
    const char *path)
{
    ecs_entity_t result = ecs_new(world);
    ecs_set(world, result, TexturePath, {.path = ECS_CONST_CAST(char*, path)});

    return result;
}

/** Run frames until no texture of a list is loading, then two more so the backend has them.
 *
 * @param world The world
 * @param textures The texture entities
 * @param count Number of texture entities
 */
static void blend_wait(
    ecs_world_t *world,
    const ecs_entity_t *textures,
    int32_t count)
{
    int32_t frames, i;
    for (frames = 0; frames < 200; frames ++) {
        bool loading = false;
        mapping_frame(world);
        for (i = 0; i < count; i ++) {
            const TextureStatus *status = ecs_get(world, textures[i], TextureStatus);
            loading |= !status || status->state == LoadPending;
        }

        if (!loading) {
            break;
        }
    }

    mapping_frame(world);
    mapping_frame(world);
}

/** Collect the batches of a mesh in the last packet of a null backend.
 *
 * @param null The backend
 * @param mesh The mesh handle
 * @param out Receives the batches
 * @param max Batches out holds
 * @return The number of batches of the mesh
 */
static int32_t blend_batches(
    const box_render_null_t *null,
    uint32_t mesh,
    const box_render_batch_t **out,
    int32_t max)
{
    int32_t i, result = 0;
    for (i = 0; i < ecs_vec_count(&null->last.batches); i ++) {
        const box_render_batch_t *b = ecs_vec_get_t(&null->last.batches, box_render_batch_t, i);
        if (b->mesh == mesh) {
            if (result < max) {
                out[result] = b;
            }

            result ++;
        }
    }

    return result;
}

/** Get the TextureBlend record of a batch with texture_blend in the last packet.
 *
 * @param null The backend
 * @param b The batch
 * @return The record
 */
static const box_render_texture_blend_t* blend_record(
    const box_render_null_t *null,
    const box_render_batch_t *b)
{
    test_assert(b->texture_blend);
    const box_render_binding_t *binding = box_render_null_binding(null, b->binding);
    test_assert(binding != NULL);
    test_bool(binding->texture_blend, true);

    return &binding->blend;
}

/** Get the handle the backend knows the image of a texture entity by.
 *
 * @param world The world
 * @param tex The texture entity
 * @return The handle, 0 before it was sent
 */
static uint32_t blend_handle(
    ecs_world_t *world,
    ecs_entity_t tex)
{
    return box_textures_handle(box_textures_get(world), tex);
}

/** Shapes with the same TextureBlend share a batch, shapes with and without one do not, and two
 * shapes whose blends differ only in a layer draw in different batches. */
void Material_texture_blend_batches(void) {
    // materials/texture_blend
    box_render_null_t *null;
    ecs_world_t *world = blend_world(&null);
    ecs_singleton_set(world, Scene, {.baked = true, .reflections = true, .punctual_shadows = true,
        .cookies = true, .environment = true, .aerial_perspective = true});
    ecs_set(world, ecs_new(world), MeshShader, {.texture_blend = true});
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_entity_t a = blend_texture(world, BLEND_RGB_PNG);
    ecs_entity_t g = blend_texture(world, BLEND_GRAY_PNG);
    ecs_entity_t grass = ecs_new(world);
    ecs_set(world, grass, PbrTextures, {.albedo = a});
    ecs_entity_t rock = ecs_new(world);
    ecs_set(world, rock, PbrTextures, {.albedo = g, .normal = a});
    ecs_entity_t earth = ecs_new(world);
    ecs_set(world, earth, PbrTextures, {.orm = g});

    ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, prefab, NGon, {.sides = 5, .radius = 0.5f});
    ecs_set(world, prefab, TextureBlend, {.layers = {grass, rock}});
    ecs_entity_t first = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, first, Position, {0, 0, 0});
    ecs_entity_t second = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, second, Position, {1, 0, 0});
    ecs_entity_t plain = cutout_shape(world, 5);

    ecs_entity_t left = cutout_shape(world, 7);
    ecs_set(world, left, TextureBlend, {.layers = {grass, rock}});
    ecs_entity_t right = cutout_shape(world, 7);
    ecs_set(world, right, TextureBlend, {.layers = {grass, earth}});
    ecs_entity_t textures[2] = { a, g };
    blend_wait(world, textures, 2);

    const box_render_batch_t *found[4];
    test_int(blend_batches(null, cutout_mesh(world, first), found, 4), 2);
    const box_render_batch_t *blended = found[0]->texture_blend ? found[0] : found[1];
    const box_render_batch_t *other = found[0]->texture_blend ? found[1] : found[0];
    test_bool(blended->texture_blend, true);
    test_bool(other->texture_blend, false);
    test_uint(blended->instance_count, 2);
    test_uint(other->instance_count, 1);
    test_uint(cutout_mesh(world, plain), cutout_mesh(world, first));

    const box_render_texture_blend_t *r = blend_record(null, blended);
    test_uint(r->count, 2);
    test_uint(r->mask, 0);
    test_assert(blend_handle(world, a) != 0);
    test_assert(blend_handle(world, g) != 0);
    test_uint(r->layers[0][BOX_RENDER_BLEND_ALBEDO], blend_handle(world, a));
    test_uint(r->layers[0][BOX_RENDER_BLEND_ORM], 0);
    test_uint(r->layers[1][BOX_RENDER_BLEND_ALBEDO], blend_handle(world, g));
    test_uint(r->layers[1][BOX_RENDER_BLEND_NORMAL], blend_handle(world, a));
    test_flt(r->transforms[1][0], 1);
    test_flt(r->transforms[1][1], 1);
    test_flt(r->transforms[1][2], 0);
    test_uint(blended->textures[0], 0);
    test_uint(blended->textures[2], 0);
    test_uint(blended->textures[3], 0);

    test_int(blend_batches(null, cutout_mesh(world, left), found, 4), 2);
    test_bool(found[0]->texture_blend, true);
    test_bool(found[1]->texture_blend, true);
    test_uint(found[0]->instance_count, 1);
    test_uint(found[1]->instance_count, 1);
    const box_render_texture_blend_t *r0 = blend_record(null, found[0]);
    const box_render_texture_blend_t *r1 = blend_record(null, found[1]);
    test_uint(r0->layers[0][BOX_RENDER_BLEND_ALBEDO], r1->layers[0][BOX_RENDER_BLEND_ALBEDO]);
    test_assert(r0->layers[1][BOX_RENDER_BLEND_ORM] != r1->layers[1][BOX_RENDER_BLEND_ORM]);

    ecs_fini(world);
    box_render_null_free(null);
}

/** An instance draws with the TextureBlend of its prefab until it sets its own, and a change of
 * the TextureBlend of the prefab reaches it. */
void Material_texture_blend_prefab(void) {
    // materials/texture_blend
    box_render_null_t *null;
    ecs_world_t *world = blend_world(&null);
    ecs_singleton_set(world, Scene, {.baked = true, .reflections = true, .punctual_shadows = true,
        .cookies = true, .environment = true, .aerial_perspective = true});
    ecs_set(world, ecs_new(world), MeshShader, {.texture_blend = true});
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_entity_t a = blend_texture(world, BLEND_RGB_PNG);
    ecs_entity_t mask = blend_texture(world, BLEND_MASK_PNG);
    ecs_entity_t grass = ecs_new(world);
    ecs_set(world, grass, PbrTextures, {.albedo = a});

    ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, prefab, NGon, {.sides = 6, .radius = 0.5f});
    ecs_set(world, prefab, PbrTextures, {.albedo = a});
    ecs_set(world, prefab, TextureBlend, {.layers = {0, grass}});
    ecs_entity_t inst = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, inst, Position, {0, 0, 0});
    ecs_entity_t textures[2] = { a, mask };
    blend_wait(world, textures, 2);

    test_bool(ecs_owns(world, inst, TextureBlend), false);
    const box_render_batch_t *found[2];
    test_int(blend_batches(null, cutout_mesh(world, inst), found, 2), 1);
    const box_render_texture_blend_t *r = blend_record(null, found[0]);
    test_uint(r->count, 2);
    test_uint(r->layers[0][BOX_RENDER_BLEND_ALBEDO], 0);
    test_uint(r->layers[1][BOX_RENDER_BLEND_ALBEDO], blend_handle(world, a));
    test_uint(r->mask, 0);

    ecs_set(world, prefab, TextureBlend, {.mask = mask, .layers = {grass}});
    mapping_frame(world);
    test_int(blend_batches(null, cutout_mesh(world, inst), found, 2), 1);
    r = blend_record(null, found[0]);
    test_uint(r->count, 1);
    test_uint(r->mask, blend_handle(world, mask));
    test_assert(r->mask != 0);
    test_uint(r->layers[0][BOX_RENDER_BLEND_ALBEDO], blend_handle(world, a));

    ecs_remove(world, prefab, TextureBlend);
    mapping_frame(world);
    test_int(blend_batches(null, cutout_mesh(world, inst), found, 2), 1);
    test_bool(found[0]->texture_blend, false);
    test_uint(found[0]->textures[0], blend_handle(world, a));

    ecs_fini(world);
    box_render_null_free(null);
}

/** A change of the TextureTransform or the PbrTextures of a layer reaches the shapes that blend
 * it, which keep their batch. */
void Material_texture_blend_layer_changes(void) {
    // materials/texture_blend
    box_render_null_t *null;
    ecs_world_t *world = blend_world(&null);
    ecs_singleton_set(world, Scene, {.baked = true, .reflections = true, .punctual_shadows = true,
        .cookies = true, .environment = true, .aerial_perspective = true});
    ecs_set(world, ecs_new(world), MeshShader, {.texture_blend = true});
    ecs_entity_t a = blend_texture(world, BLEND_RGB_PNG);
    ecs_entity_t g = blend_texture(world, BLEND_GRAY_PNG);
    ecs_entity_t layer = ecs_new(world);
    ecs_set(world, layer, PbrTextures, {.albedo = a});
    ecs_entity_t e = cutout_shape(world, 8);
    ecs_set(world, e, TextureBlend, {.layers = {layer}});
    ecs_entity_t textures[2] = { a, g };
    blend_wait(world, textures, 2);

    const box_render_batch_t *found[2];
    test_int(blend_batches(null, cutout_mesh(world, e), found, 2), 1);
    const box_render_texture_blend_t *r = blend_record(null, found[0]);
    test_flt(r->transforms[0][0], 1);
    test_uint(r->layers[0][BOX_RENDER_BLEND_ALBEDO], blend_handle(world, a));
    int32_t batch = ecs_get(world, e, DrawSlot)->batch;

    ecs_set(world, layer, TextureTransform, {.scale_x = 20, .scale_y = 10, .offset_x = 0.5f});
    mapping_frame(world);
    test_int(blend_batches(null, cutout_mesh(world, e), found, 2), 1);
    r = blend_record(null, found[0]);
    test_flt(r->transforms[0][0], 20);
    test_flt(r->transforms[0][1], 10);
    test_flt(r->transforms[0][2], 0.5f);
    test_flt(r->transforms[0][3], 0);
    test_int(ecs_get(world, e, DrawSlot)->batch, batch);

    ecs_set(world, layer, PbrTextures, {.albedo = g, .orm = a});
    mapping_frame(world);
    test_int(blend_batches(null, cutout_mesh(world, e), found, 2), 1);
    r = blend_record(null, found[0]);
    test_uint(r->layers[0][BOX_RENDER_BLEND_ALBEDO], blend_handle(world, g));
    test_uint(r->layers[0][BOX_RENDER_BLEND_ORM], blend_handle(world, a));
    test_uint(r->layers[0][BOX_RENDER_BLEND_NORMAL], 0);
    test_int(ecs_get(world, e, DrawSlot)->batch, batch);

    ecs_remove(world, layer, PbrTextures);
    mapping_frame(world);
    test_int(blend_batches(null, cutout_mesh(world, e), found, 2), 1);
    r = blend_record(null, found[0]);
    test_uint(r->layers[0][BOX_RENDER_BLEND_ALBEDO], 0);
    test_uint(r->count, 1);

    ecs_fini(world);
    box_render_null_free(null);
}

/** A deleted layer entity, whose id the TextureBlend still holds, contributes the defaults like
 * a layer without PbrTextures, and the shape keeps blending. */
void Material_texture_blend_layer_deleted(void) {
    // materials/texture_blend
    box_render_null_t *null;
    ecs_world_t *world = blend_world(&null);
    ecs_singleton_set(world, Scene, {.baked = true, .reflections = true, .punctual_shadows = true,
        .cookies = true, .environment = true, .aerial_perspective = true});
    ecs_set(world, ecs_new(world), MeshShader, {.texture_blend = true});
    ecs_entity_t a = blend_texture(world, BLEND_RGB_PNG);
    ecs_entity_t g = blend_texture(world, BLEND_GRAY_PNG);
    ecs_entity_t grass = ecs_new(world);
    ecs_set(world, grass, PbrTextures, {.albedo = a, .normal = g});
    ecs_set(world, grass, TextureTransform, {.scale_x = 4, .scale_y = 4});
    ecs_entity_t rock = ecs_new(world);
    ecs_set(world, rock, PbrTextures, {.albedo = g});
    ecs_entity_t e = cutout_shape(world, 9);
    ecs_set(world, e, TextureBlend, {.layers = {grass, rock}});
    ecs_entity_t textures[2] = { a, g };
    blend_wait(world, textures, 2);

    const box_render_batch_t *found[2];
    test_int(blend_batches(null, cutout_mesh(world, e), found, 2), 1);
    const box_render_texture_blend_t *r = blend_record(null, found[0]);
    test_uint(r->layers[0][BOX_RENDER_BLEND_ALBEDO], blend_handle(world, a));
    test_flt(r->transforms[0][0], 4);

    ecs_delete(world, grass);
    mapping_frame(world);
    test_int(blend_batches(null, cutout_mesh(world, e), found, 2), 1);
    test_bool(found[0]->texture_blend, true);
    r = blend_record(null, found[0]);
    test_uint(r->count, 2);
    test_uint(r->layers[0][BOX_RENDER_BLEND_ALBEDO], 0);
    test_uint(r->layers[0][BOX_RENDER_BLEND_ORM], 0);
    test_uint(r->layers[0][BOX_RENDER_BLEND_NORMAL], 0);
    test_flt(r->transforms[0][0], 1);
    test_flt(r->transforms[0][1], 1);
    test_uint(r->layers[1][BOX_RENDER_BLEND_ALBEDO], blend_handle(world, g));

    ecs_fini(world);
    box_render_null_free(null);
}

/** The contrast and the heights of a TextureBlend reach the record of its batch, the bind group
 * key of the backend, as the layers do: with a contrast of 0 the heights stay 0 so they split no
 * bind group, with a contrast above 0 each layer carries the handle of its height.
 *
 * A change of the contrast, of a height or of the image of a height updates the record, and the
 * shape keeps its batch. A contrast that is negative or not finite is 0. */
void Material_texture_blend_height_record(void) {
    // materials/texture_blend
    box_render_null_t *null;
    ecs_world_t *world = blend_world(&null);
    ecs_singleton_set(world, Scene, {.baked = true, .reflections = true, .punctual_shadows = true,
        .cookies = true, .environment = true, .aerial_perspective = true});
    ecs_set(world, ecs_new(world), MeshShader, {.texture_blend = true});
    ecs_entity_t a = blend_texture(world, BLEND_RGB_PNG);
    ecs_entity_t g = blend_texture(world, BLEND_GRAY_PNG);
    ecs_entity_t h = blend_texture(world, BLEND_GRAY_PNG);
    ecs_entity_t grass = ecs_new(world);
    ecs_set(world, grass, PbrTextures, {.albedo = a});
    ecs_entity_t cobble = ecs_new(world);
    ecs_set(world, cobble, PbrTextures, {.albedo = g});
    ecs_set(world, cobble, TextureTransform, {.scale_x = 4, .scale_y = 4});
    ecs_entity_t e = cutout_shape(world, 8);
    ecs_set(world, e, TextureBlend, {.layers = {grass, cobble}, .heights = {0, h}});
    ecs_entity_t textures[3] = { a, g, h };
    blend_wait(world, textures, 3);

    const box_render_batch_t *found[2];
    test_int(blend_batches(null, cutout_mesh(world, e), found, 2), 1);
    const box_render_texture_blend_t *r = blend_record(null, found[0]);
    test_flt(r->contrast, 0);
    test_uint(r->layers[0][BOX_RENDER_BLEND_HEIGHT], 0);
    test_uint(r->layers[1][BOX_RENDER_BLEND_HEIGHT], 0);
    int32_t batch = ecs_get(world, e, DrawSlot)->batch;

    ecs_set(world, e, TextureBlend, {.layers = {grass, cobble}, .heights = {0, h},
        .contrast = 16});
    mapping_frame(world);
    test_int(blend_batches(null, cutout_mesh(world, e), found, 2), 1);
    r = blend_record(null, found[0]);
    test_flt(r->contrast, 16);
    test_assert(blend_handle(world, h) != 0);
    test_uint(r->layers[0][BOX_RENDER_BLEND_HEIGHT], 0);
    test_uint(r->layers[1][BOX_RENDER_BLEND_HEIGHT], blend_handle(world, h));
    test_uint(r->layers[1][BOX_RENDER_BLEND_ALBEDO], blend_handle(world, g));
    test_flt(r->transforms[1][0], 4);
    test_int(ecs_get(world, e, DrawSlot)->batch, batch);

    ecs_set(world, e, TextureBlend, {.layers = {grass, cobble}, .heights = {a, g},
        .contrast = 16});
    mapping_frame(world);
    test_int(blend_batches(null, cutout_mesh(world, e), found, 2), 1);
    r = blend_record(null, found[0]);
    test_uint(r->layers[0][BOX_RENDER_BLEND_HEIGHT], blend_handle(world, a));
    test_uint(r->layers[1][BOX_RENDER_BLEND_HEIGHT], blend_handle(world, g));
    test_int(ecs_get(world, e, DrawSlot)->batch, batch);

    ecs_set(world, e, TextureBlend, {.layers = {grass, cobble}, .heights = {0, h},
        .contrast = 16});
    ecs_set(world, h, TexturePath, {.path = ECS_CONST_CAST(char*, BLEND_RGB_PNG)});
    blend_wait(world, &h, 1);
    test_int(blend_batches(null, cutout_mesh(world, e), found, 2), 1);
    r = blend_record(null, found[0]);
    test_assert(blend_handle(world, h) != 0);
    test_uint(r->layers[1][BOX_RENDER_BLEND_HEIGHT], blend_handle(world, h));
    test_int(ecs_get(world, e, DrawSlot)->batch, batch);

    ecs_set(world, e, TextureBlend, {.layers = {grass, cobble}, .heights = {0, h},
        .contrast = -2});
    mapping_frame(world);
    test_int(blend_batches(null, cutout_mesh(world, e), found, 2), 1);
    r = blend_record(null, found[0]);
    test_flt(r->contrast, 0);
    test_uint(r->layers[1][BOX_RENDER_BLEND_HEIGHT], 0);

    ecs_set(world, e, TextureBlend, {.layers = {grass, cobble}, .heights = {0, h},
        .contrast = NAN});
    mapping_frame(world);
    test_int(blend_batches(null, cutout_mesh(world, e), found, 2), 1);
    r = blend_record(null, found[0]);
    test_flt(r->contrast, 0);
    test_uint(r->layers[1][BOX_RENDER_BLEND_HEIGHT], 0);

    ecs_fini(world);
    box_render_null_free(null);
}

/** Two shapes whose blends have the same layers but differ in their contrast, or only in a
 * height with the same contrast, draw with records that differ, so they bind different groups;
 * instances of a prefab with a contrast share its batch and record. */
void Material_texture_blend_height_key(void) {
    // materials/texture_blend
    box_render_null_t *null;
    ecs_world_t *world = blend_world(&null);
    ecs_singleton_set(world, Scene, {.baked = true, .reflections = true, .punctual_shadows = true,
        .cookies = true, .environment = true, .aerial_perspective = true});
    ecs_set(world, ecs_new(world), MeshShader, {.texture_blend = true});
    ecs_entity_t a = blend_texture(world, BLEND_RGB_PNG);
    ecs_entity_t g = blend_texture(world, BLEND_GRAY_PNG);
    ecs_entity_t grass = ecs_new(world);
    ecs_set(world, grass, PbrTextures, {.albedo = a});
    ecs_entity_t cobble = ecs_new(world);
    ecs_set(world, cobble, PbrTextures, {.albedo = g});

    ecs_entity_t linear = cutout_shape(world, 7);
    ecs_set(world, linear, TextureBlend, {.layers = {grass, cobble}, .heights = {0, g}});
    ecs_entity_t sharp = cutout_shape(world, 7);
    ecs_set(world, sharp, TextureBlend, {.layers = {grass, cobble}, .heights = {0, g},
        .contrast = 24});

    ecs_entity_t left = cutout_shape(world, 9);
    ecs_set(world, left, TextureBlend, {.layers = {grass, cobble}, .heights = {0, g},
        .contrast = 24});
    ecs_entity_t right = cutout_shape(world, 9);
    ecs_set(world, right, TextureBlend, {.layers = {grass, cobble}, .heights = {0, a},
        .contrast = 24});

    ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, prefab, NGon, {.sides = 5, .radius = 0.5f});
    ecs_set(world, prefab, TextureBlend, {.layers = {grass, cobble}, .heights = {a, g},
        .contrast = 8});
    ecs_entity_t first = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, first, Position, {0, 0, 0});
    ecs_entity_t second = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, second, Position, {1, 0, 0});

    ecs_entity_t textures[2] = { a, g };
    blend_wait(world, textures, 2);

    const box_render_batch_t *found[4];
    test_int(blend_batches(null, cutout_mesh(world, linear), found, 4), 2);
    const box_render_texture_blend_t *r0 = blend_record(null, found[0]);
    const box_render_texture_blend_t *r1 = blend_record(null, found[1]);
    test_assert(r0->contrast != r1->contrast);
    test_assert(ecs_os_memcmp(r0, r1, ECS_SIZEOF(box_render_texture_blend_t)) != 0);
    const box_render_texture_blend_t *flat = r0->contrast == 0 ? r0 : r1;
    test_uint(flat->layers[1][BOX_RENDER_BLEND_HEIGHT], 0);

    test_int(blend_batches(null, cutout_mesh(world, left), found, 4), 2);
    r0 = blend_record(null, found[0]);
    r1 = blend_record(null, found[1]);
    test_flt(r0->contrast, 24);
    test_flt(r1->contrast, 24);
    test_uint(r0->layers[1][BOX_RENDER_BLEND_ALBEDO], r1->layers[1][BOX_RENDER_BLEND_ALBEDO]);
    test_assert(r0->layers[1][BOX_RENDER_BLEND_HEIGHT] != r1->layers[1][BOX_RENDER_BLEND_HEIGHT]);
    test_assert(ecs_os_memcmp(r0, r1, ECS_SIZEOF(box_render_texture_blend_t)) != 0);

    test_int(blend_batches(null, cutout_mesh(world, first), found, 4), 1);
    test_uint(found[0]->instance_count, 2);
    r0 = blend_record(null, found[0]);
    test_flt(r0->contrast, 8);
    test_uint(r0->layers[0][BOX_RENDER_BLEND_HEIGHT], blend_handle(world, a));
    test_uint(r0->layers[1][BOX_RENDER_BLEND_HEIGHT], blend_handle(world, g));

    ecs_fini(world);
    box_render_null_free(null);
}

/** Check that a mesh draws in one batch with the TextureBlend whose layer 0 samples an image,
 * and get that batch.
 *
 * @param world The world
 * @param null The backend
 * @param e The shape
 * @param tex The texture entity of the albedo of layer 0
 * @return The batch
 */
static const box_render_batch_t* blend_only_batch(
    ecs_world_t *world,
    const box_render_null_t *null,
    ecs_entity_t e,
    ecs_entity_t tex)
{
    const box_render_batch_t *found[2];
    test_int(blend_batches(null, cutout_mesh(world, e), found, 2), 1);
    test_bool(found[0]->texture_blend, true);
    test_uint(blend_record(null, found[0])->layers[0][BOX_RENDER_BLEND_ALBEDO],
        blend_handle(world, tex));

    return found[0];
}

/** A shape with a TextureBlend blends whatever draws it: alpha tested in the opaque pass and
 * the shadow pass, with AlphaBlend or an Opacity under 1 in the sorted blended pass, with
 * Transmission in the transmissive pass, and with a triplanar TextureMapping.
 *
 * Its own albedo, which the blend replaces, is not bound, and without the alpha test and the
 * blend mode it still blends, now opaque. */
void Material_texture_blend_every_shape(void) {
    // materials/texture_blend
    box_render_null_t *null;
    ecs_world_t *world = blend_world(&null);
    ecs_singleton_set(world, Scene, {.baked = true, .reflections = true, .punctual_shadows = true,
        .cookies = true, .environment = true, .aerial_perspective = true});
    ecs_set(world, ecs_new(world), MeshShader, {.alpha_cutout = true, .texture_blend = true});
    ecs_set(world, ecs_new(world), MeshShader, {.blend = AlphaBlend, .texture_blend = true});
    ecs_set(world, ecs_new(world), MeshShader, {.transmission = true, .texture_blend = true});
    ecs_set(world, ecs_new(world), MeshShader, {.texture_blend = true, .triplanar = true});
    ecs_entity_t a = blend_texture(world, BLEND_RGB_PNG);
    ecs_entity_t g = blend_texture(world, BLEND_GRAY_PNG);
    ecs_entity_t layer = ecs_new(world);
    ecs_set(world, layer, PbrTextures, {.albedo = a});
    ecs_entity_t cut = cutout_shape(world, 9);
    ecs_set(world, cut, Position, {-2, 0, 0});
    ecs_set(world, cut, PbrTextures, {.albedo = g});
    ecs_set(world, cut, TextureBlend, {.layers = {layer}});
    ecs_set(world, cut, AlphaCutoff, {0.5f});
    ecs_entity_t blended = cutout_shape(world, 10);
    ecs_set(world, blended, TextureBlend, {.layers = {layer}});
    ecs_set(world, blended, BlendMode, {AlphaBlend});
    ecs_entity_t faded = cutout_shape(world, 11);
    ecs_set(world, faded, Position, {0, 1, 0});
    ecs_set(world, faded, TextureBlend, {.layers = {layer}});
    ecs_set(world, faded, Opacity, {0.5f});
    ecs_entity_t clear = cutout_shape(world, 12);
    ecs_set(world, clear, Position, {2, 0, 0});
    ecs_set(world, clear, TextureBlend, {.layers = {layer}});
    ecs_set(world, clear, Transmission, {.transmission_factor = 1, .ior = 1.5f});
    ecs_entity_t mapped = cutout_shape(world, 13);
    ecs_set(world, mapped, Position, {0, -1, 0});
    ecs_set(world, mapped, TextureBlend, {.layers = {layer}});
    ecs_set(world, mapped, TextureMapping, {.mode = MappingWorld, .size = 1, .blend = 0.5f});
    ecs_entity_t textures[2] = { a, g };
    blend_wait(world, textures, 2);

    const box_render_batch_t *b = blend_only_batch(world, null, cut, a);
    test_bool(b->cutout, true);
    test_int(b->blend, Opaque);
    test_int(b->view, -1);
    test_bool(b->shadow, true);
    test_bool(b->transmissive, false);
    test_uint(b->textures[0], 0);

    b = blend_only_batch(world, null, blended, a);
    test_int(b->blend, AlphaBlend);
    test_bool(b->listed, true);
    test_assert(b->view >= 0);
    test_bool(b->cutout, false);
    test_bool(b->transmissive, false);

    b = blend_only_batch(world, null, faded, a);
    test_int(b->blend, AlphaBlend);
    test_bool(b->listed, true);
    test_assert(b->view >= 0);

    b = blend_only_batch(world, null, clear, a);
    test_bool(b->transmissive, true);
    test_int(b->blend, AlphaBlend);
    test_bool(b->listed, true);
    test_assert(b->view >= 0);
    test_bool(b->cutout, false);
    test_bool(b->shadow, false);

    b = blend_only_batch(world, null, mapped, a);
    test_int(b->blend, Opaque);
    test_bool(b->cutout, false);
    test_int(b->view, -1);

    ecs_remove(world, cut, AlphaCutoff);
    ecs_remove(world, blended, BlendMode);
    mapping_frame(world);
    b = blend_only_batch(world, null, cut, a);
    test_bool(b->cutout, false);
    test_int(b->blend, Opaque);
    b = blend_only_batch(world, null, blended, a);
    test_int(b->blend, Opaque);
    test_int(b->view, -1);

    ecs_fini(world);
    box_render_null_free(null);
}

/** Batches that bind the same textures share one binding, a batch without textures binds none,
 * and the binding is destroyed once the last batch that holds it is gone. */
void Material_texture_binding_shared(void) {
    // materials/pbr
    box_render_null_t *null;
    ecs_world_t *world = blend_world(&null);
    ecs_entity_t a = blend_texture(world, BLEND_RGB_PNG);
    ecs_entity_t five = cutout_shape(world, 5);
    ecs_entity_t seven = cutout_shape(world, 7);
    ecs_entity_t plain = cutout_shape(world, 6);
    ecs_set(world, five, PbrTextures, {.albedo = a});
    ecs_set(world, seven, PbrTextures, {.albedo = a});
    blend_wait(world, &a, 1);

    const box_render_batch_t *found[2];
    test_int(blend_batches(null, cutout_mesh(world, five), found, 2), 1);
    uint32_t binding = found[0]->binding;
    test_assert(binding != 0);
    test_uint(found[0]->textures[0], blend_handle(world, a));
    test_int(blend_batches(null, cutout_mesh(world, seven), found, 2), 1);
    test_uint(found[0]->binding, binding);
    test_int(blend_batches(null, cutout_mesh(world, plain), found, 2), 1);
    test_uint(found[0]->binding, 0);

    ecs_delete(world, five);
    mapping_frame(world);
    int32_t destroyed = 0, frames, i;
    for (i = 0; i < ecs_vec_count(&null->last.resources); i ++) {
        const box_render_resource_t *r = ecs_vec_get_t(
            &null->last.resources, box_render_resource_t, i);
        destroyed += r->kind == BOX_RENDER_BINDING && r->op == BOX_RENDER_DESTROY;
    }

    test_int(destroyed, 0);
    ecs_delete(world, seven);
    for (frames = 0; frames < 3; frames ++) {
        mapping_frame(world);
        for (i = 0; i < ecs_vec_count(&null->last.resources); i ++) {
            const box_render_resource_t *r = ecs_vec_get_t(
                &null->last.resources, box_render_resource_t, i);
            destroyed += r->kind == BOX_RENDER_BINDING && r->op == BOX_RENDER_DESTROY &&
                r->handle == binding;
        }
    }

    test_int(destroyed, 1);

    ecs_fini(world);
    box_render_null_free(null);
}

/** The offsets wrap to 0..2, stay positive and keep their precision after hours: two frames
 * 1/60 s apart at 10^6 s differ by velocity / 60, and the wrap does not jump. */
void Material_texture_scroll_wrap(void) {
    // materials/texture_scroll
    float out[4], next[4];
    box_draws_texture_scroll(NULL, 1000, out);
    test_flt(out[0], 0);
    test_flt(out[1], 0);
    test_flt(out[2], 0);
    test_flt(out[3], 0);

    TextureScroll scroll = { .velocity = {0.37f, -0.23f}, .normal_velocity = {-1.3f, 0.051f} };
    box_draws_texture_scroll(&scroll, 0, out);
    test_flt(out[0], 0);
    test_flt(out[1], 0);

    box_draws_texture_scroll(&scroll, 1, out);
    test_assert(fabsf(out[0] - 0.37f) < 1e-6f);
    test_assert(fabsf(out[1] - (2.0f - 0.23f)) < 1e-6f);
    test_assert(fabsf(out[2] - (2.0f - 1.3f)) < 1e-6f);
    test_assert(fabsf(out[3] - 0.051f) < 1e-6f);

    const float *v = scroll.velocity;
    const float *n = scroll.normal_velocity;
    float velocity[4] = { v[0], v[1], n[0], n[1] };
    double starts[3] = { 1e6, 4.0 * 3600.0, 1e6 + 12345.678 };
    int32_t s, f, k;
    for (s = 0; s < 3; s ++) {
        for (f = 0; f < 600; f ++) {
            double t = starts[s] + (double)f / 60.0;
            box_draws_texture_scroll(&scroll, t, out);
            box_draws_texture_scroll(&scroll, t + 1.0 / 60.0, next);
            for (k = 0; k < 4; k ++) {
                test_assert(out[k] >= 0.0f && out[k] < 2.0f);
                float d = next[k] - out[k];
                if (d > 1.0f) {
                    d -= 2.0f;
                } else if (d < -1.0f) {
                    d += 2.0f;
                }

                test_assert(fabsf(d - velocity[k] / 60.0f) < 1e-5f);
            }
        }
    }

    TextureScroll broken = { .velocity = {NAN, INFINITY}, .normal_velocity = {-INFINITY, 1} };
    box_draws_texture_scroll(&broken, 10.5, out);
    test_flt(out[0], 0);
    test_flt(out[1], 0);
    test_flt(out[2], 0);
    test_flt(out[3], 0.5f);
}

/** The phase wraps to 0..1 in double precision, so it stays exact after hours of uptime. */
void Material_distortion_phase(void) {
    // materials/distortion
    test_flt(box_draws_distortion_phase(0.5f, 0), 0);
    test_flt(box_draws_distortion_phase(0.5f, 1.5), 0.75f);
    test_flt(box_draws_distortion_phase(-0.5f, 1.5), 0.25f);
    test_flt(box_draws_distortion_phase(0, 12345.0), 0);
    test_flt(box_draws_distortion_phase(NAN, 2), 0);
    test_flt(box_draws_distortion_phase(0.5f, INFINITY), 0);

    /* Ten hours in, a frame still moves the phase by speed times the frame time */
    double t = 36000.0 + 0.125;
    float a = box_draws_distortion_phase(0.5f, t);
    float b = box_draws_distortion_phase(0.5f, t + 1.0 / 60.0);
    test_assert(fabsf(a - 0.0625f) < 1e-5f);
    test_assert(fabsf(b - a - 0.5f / 60.0f) < 1e-5f);
    int32_t i;
    for (i = 0; i < 100; i ++) {
        float p = box_draws_distortion_phase(0.37f, 1e6 + (double)i * 0.01);
        test_assert(p >= 0.0f && p < 1.0f);
    }
}

/** The phase of the shore waves is the time over the period wrapped to [0, 1) in double
 * precision: it moves on smoothly after hours of render time and is 0 for a period or a time
 * that is not usable. */
void Material_water_shore_wrap(void) {
    // materials/water
    test_flt(box_draws_water_shore_phase(0, 10), 0);
    test_flt(box_draws_water_shore_phase(-2, 10), 0);
    test_flt(box_draws_water_shore_phase(NAN, 10), 0);
    test_flt(box_draws_water_shore_phase(INFINITY, 10), 0);
    test_flt(box_draws_water_shore_phase(4, NAN), 0);
    test_flt(box_draws_water_shore_phase(4, INFINITY), 0);
    test_flt(box_draws_water_shore_phase(4, 0), 0);
    test_assert(fabsf(box_draws_water_shore_phase(4, 1) - 0.25f) < 1e-6f);
    test_assert(fabsf(box_draws_water_shore_phase(4, 6) - 0.5f) < 1e-6f);
    test_flt(box_draws_water_shore_phase(4, 8), 0);

    /* A negative time wraps to a positive phase */
    test_assert(fabsf(box_draws_water_shore_phase(4, -1) - 0.75f) < 1e-6f);

    /* After hours the phase still advances by a frame over the period every frame */
    float period = 5.5f;
    double starts[3] = { 1e6, 4.0 * 3600.0, 1e6 + 12345.678 };
    int32_t s, f;
    for (s = 0; s < 3; s ++) {
        for (f = 0; f < 600; f ++) {
            double t = starts[s] + (double)f / 60.0;
            float a = box_draws_water_shore_phase(period, t);
            float b = box_draws_water_shore_phase(period, t + 1.0 / 60.0);
            test_assert(a >= 0.0f && a < 1.0f);
            float d = b - a;
            if (d < -0.5f) {
                d += 1.0f;
            }

            test_assert(fabsf(d - 1.0f / (60.0f * period)) < 1e-4f);
        }
    }
}

static char material_error[1024];

static void material_capture_error(
    int32_t level,
    const char *file,
    int32_t line,
    const char *msg)
{
    (void)file;
    (void)line;
    int32_t n = 0;
    if (level > -3 || material_error[0]) {
        return;
    }

    for (; *msg && n < ECS_SIZEOF(material_error) - 1; msg ++) {
        if (*msg == '\033') {
            while (*msg && *msg != 'm') {
                msg ++;
            }
        } else {
            material_error[n ++] = *msg;
        }
    }

    material_error[n] = '\0';
}

/** A texture name that does not resolve in a PbrTextures of a prefab child fails the update of
 * its script with an error at its line, and the child and its instances keep the PbrTextures and
 * the texture Mapping of the last good evaluation. */
void Material_unresolved_texture_keeps_last_good(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_script(world, {
        .entity = ecs_entity(world, { .name = "textures" }),
        .code = "wood {}\n"
    });
    ecs_entity_t lib = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "lib" }),
        .code =
            "using box.material\n"
            "@tree ChildOf\n"
            "prefab Thing {\n"
            "  child {\n"
            "    PbrTextures: {albedo: wood}\n"
            "    box.material.texture.Mapping: {mode: MappingFit, size: 2}\n"
            "  }\n"
            "}\n"
    });
    ecs_script(world, {
        .entity = ecs_entity(world, { .name = "scene" }),
        .code = "thing : Thing {}\n"
    });
    ecs_entity_t wood = ecs_lookup(world, "wood");
    ecs_entity_t child = ecs_lookup(world, "Thing.child");
    ecs_entity_t inst = ecs_lookup(world, "thing.child");
    test_assert(wood != 0);
    test_assert(child != 0);
    test_assert(inst != 0);

    material_error[0] = '\0';
    ecs_os_api_log_t log = ecs_os_api.log_;
    ecs_os_api.log_ = material_capture_error;
    int r = ecs_script_update(world, lib, 0,
        "using box.material\n"
        "@tree ChildOf\n"
        "prefab Thing {\n"
        "  child {\n"
        "    PbrTextures: {albedo: undeclared_tex}\n"
        "    box.material.texture.Mapping: {mode: MappingFit, size: 3}\n"
        "  }\n"
        "}\n");
    ecs_os_api.log_ = log;
    test_assert(r != 0);
    test_assert(strstr(material_error, "lib: 5: unresolved reference 'undeclared_tex'") != NULL);
    const EcsScript *s = ecs_get(world, lib, EcsScript);
    test_assert(s->error != NULL);

    ecs_progress(world, 0);
    test_uint(ecs_lookup(world, "Thing.child"), child);
    test_uint(ecs_lookup(world, "thing.child"), inst);
    ecs_entity_t e[2] = {child, inst};
    int32_t i;
    for (i = 0; i < 2; i ++) {
        const PbrTextures *t = ecs_get(world, e[i], PbrTextures);
        test_assert(t != NULL);
        test_uint(t->albedo, wood);
        const TextureMapping *m = ecs_get(world, e[i], TextureMapping);
        test_assert(m != NULL);
        test_flt(m->size, 2);
    }

    ecs_fini(world);
}
