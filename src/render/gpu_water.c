/**
 * @file render/gpu_water.c
 * @brief Water fields of the webgpu backend: the fields of WaterRipples (gpu_ripples.c) and the
 * spectra of WaterSpectrum (gpu_spectrum.c) behind one interface, and the registry each keeps
 * its fields in, keyed by the owner of the component and its scene.
 */

#include "gpu_water.h"

#ifdef BOX_RENDER_WGPU

void box_gpu_water_registry_init(
    box_gpu_water_registry_t *r,
    ecs_size_t size,
    box_gpu_water_free_t free)
{
    ecs_vec_init_t(NULL, &r->entries, box_gpu_water_entry_t*, 0);
    r->size = size;
    r->free = free;
}

void box_gpu_water_registry_fini(
    box_gpu_water_registry_t *r)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&r->entries); i ++) {
        r->free(*ecs_vec_get_t(&r->entries, box_gpu_water_entry_t*, i));
    }

    ecs_vec_fini_t(NULL, &r->entries, box_gpu_water_entry_t*);
}

box_gpu_water_entry_t* box_gpu_water_find(
    const box_gpu_water_registry_t *r,
    ecs_entity_t water,
    ecs_entity_t scene,
    bool any_scene)
{
    box_gpu_water_entry_t *result = NULL;
    int32_t i;
    for (i = 0; r && i < ecs_vec_count(&r->entries) && !result; i ++) {
        box_gpu_water_entry_t *e = *ecs_vec_get_t(&r->entries, box_gpu_water_entry_t*, i);
        if (e->water == water && (any_scene || e->scene == scene)) {
            result = e;
        }
    }

    return result;
}

box_gpu_water_entry_t* box_gpu_water_of_scene(
    const box_gpu_water_registry_t *r,
    ecs_entity_t scene)
{
    box_gpu_water_entry_t *result = NULL;
    int32_t i;
    for (i = 0; r && i < ecs_vec_count(&r->entries) && !result; i ++) {
        box_gpu_water_entry_t *e = *ecs_vec_get_t(&r->entries, box_gpu_water_entry_t*, i);
        if (e->scene == scene) {
            result = e;
        }
    }

    return result;
}

void box_gpu_water_mark(
    box_gpu_water_registry_t *r,
    ecs_entity_t water,
    ecs_entity_t scene)
{
    box_gpu_water_entry_t *e = box_gpu_water_find(r, water, scene, false);
    if (e) {
        e->used = true;
    }
}

void box_gpu_water_sweep(
    box_gpu_water_registry_t *r)
{
    int32_t i;
    for (i = ecs_vec_count(&r->entries) - 1; i >= 0; i --) {
        box_gpu_water_entry_t *e = *ecs_vec_get_t(&r->entries, box_gpu_water_entry_t*, i);
        if (!e->used) {
            r->free(e);
            ecs_vec_remove_t(&r->entries, box_gpu_water_entry_t*, i);
        } else {
            e->used = false;
        }
    }
}

box_gpu_water_entry_t* box_gpu_water_ensure(
    box_gpu_water_registry_t *r,
    ecs_entity_t water,
    ecs_entity_t scene,
    bool *created)
{
    box_gpu_water_entry_t *result = box_gpu_water_find(r, water, scene, false);
    if (created) {
        *created = !result;
    }

    if (!result) {
        result = ecs_os_calloc(r->size);
        result->water = water;
        result->scene = scene;
        *ecs_vec_append_t(NULL, &r->entries, box_gpu_water_entry_t*) = result;
    }

    return result;
}

box_gpu_t* box_gpu_water_backend(
    ecs_world_t *world)
{
    box_render_gpu_stats_t stats;
    box_gpu_t *result = NULL;
    if (!box_render_gpu_stats(world, &stats) || !stats.ready) {
        goto done;
    }

    result = box_render_get_backend(world)->ctx;
    bool renders = ecs_os_thread_self() == result->thread;
    ecs_assert(renders, ECS_INVALID_OPERATION,
        "reading a water field needs RenderSettings.main_thread and box_render_sync");
    result = renders ? result : NULL;
done:
    return result;
}

void box_gpu_water_fields_init(
    box_gpu_t *gpu)
{
    box_gpu_ripples_init(gpu);
    box_gpu_spectra_init(gpu);
}

void box_gpu_water_fields_fini(
    box_gpu_t *gpu)
{
    box_gpu_ripples_fini(gpu);
    box_gpu_spectra_fini(gpu);
}

void box_gpu_water_fields_simulate(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    box_gpu_ripples_simulate(gpu, packet);
    box_gpu_spectra_evolve(gpu, packet);
}

void box_gpu_water_fields_layout(
    WGPUBindGroupLayoutEntry *entries)
{
    box_gpu_ripples_layout(entries);
    box_gpu_spectra_layout(entries);
}

void box_gpu_water_fields_bindings(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    WGPUBindGroupEntry *entries)
{
    box_gpu_ripples_bindings(gpu, v, entries);
    box_gpu_spectra_bindings(gpu, v, entries);
}

void box_gpu_water_fields_uniforms(
    const box_gpu_t *gpu,
    const box_render_view_t *v,
    box_gpu_view_uniforms_t *u)
{
    box_gpu_ripples_uniforms(gpu, v, u);
    box_gpu_spectra_uniforms(gpu, v, u);
}

#endif
