/**
 * @file render/gpu_water.h
 * @brief Water fields of the webgpu backend: the registry of the fields of WaterRipples
 * (gpu_ripples.c) and the spectra of WaterSpectrum (gpu_spectrum.c), and the functions of each
 * kind behind box_gpu_water_fields_* (gpu_water.c).
 */

#ifndef BOX_RENDER_GPU_WATER_H
#define BOX_RENDER_GPU_WATER_H

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** Head of a field in a registry, the first member of the field */
typedef struct box_gpu_water_entry_t {
    ecs_entity_t water;             /**< Entity that owns the component, the key with the
                                     *   scene */
    ecs_entity_t scene;             /**< Scene root of the field, 0 for the default scene */
    bool used;                      /**< A record of the packet being swept has the field */
} box_gpu_water_entry_t;

/** Release a field and free it.
 *
 * @param entry The head of the field
 */
typedef void (*box_gpu_water_free_t)(
    box_gpu_water_entry_t *entry);

/** The fields of one kind, keyed by their owner and scene */
typedef struct box_gpu_water_registry_t {
    ecs_vec_t entries;              /**< box_gpu_water_entry_t*, the heads of the fields */
    ecs_size_t size;                /**< Bytes of a field */
    box_gpu_water_free_t free;      /**< Releases and frees a field */
} box_gpu_water_registry_t;

/** Initialize an empty registry.
 *
 * @param r The registry
 * @param size Bytes of a field, which starts with a box_gpu_water_entry_t
 * @param free Releases and frees a field
 */
void box_gpu_water_registry_init(
    box_gpu_water_registry_t *r,
    ecs_size_t size,
    box_gpu_water_free_t free);

/** Free the fields of a registry and the registry storage.
 *
 * @param r The registry
 */
void box_gpu_water_registry_fini(
    box_gpu_water_registry_t *r);

/** Find a field by its owner.
 *
 * @param r The registry, NULL for none
 * @param water The owner of the component
 * @param scene The scene root of the field
 * @param any_scene Whether to take the first field of the owner in any scene
 * @return The head of the field, NULL for none
 */
box_gpu_water_entry_t* box_gpu_water_find(
    const box_gpu_water_registry_t *r,
    ecs_entity_t water,
    ecs_entity_t scene,
    bool any_scene);

/** Find the first field of a scene, the one the views of the scene bind.
 *
 * @param r The registry, NULL for none
 * @param scene The scene root
 * @return The head of the field, NULL for none
 */
box_gpu_water_entry_t* box_gpu_water_of_scene(
    const box_gpu_water_registry_t *r,
    ecs_entity_t scene);

/** Mark the field of a record of the packet as used, so box_gpu_water_sweep keeps it.
 *
 * @param r The registry
 * @param water The owner of the component
 * @param scene The scene root of the field
 */
void box_gpu_water_mark(
    box_gpu_water_registry_t *r,
    ecs_entity_t water,
    ecs_entity_t scene);

/** Free the fields that were not marked since the last sweep and clear the marks.
 *
 * @param r The registry
 */
void box_gpu_water_sweep(
    box_gpu_water_registry_t *r);

/** Get the field of an owner in a scene, created zeroed when there is none.
 *
 * @param r The registry
 * @param water The owner of the component
 * @param scene The scene root of the field
 * @param created Receives whether the field was created, NULL to ignore
 * @return The head of the field
 */
box_gpu_water_entry_t* box_gpu_water_ensure(
    box_gpu_water_registry_t *r,
    ecs_entity_t water,
    ecs_entity_t scene,
    bool *created);

/** Create the layouts and placeholder of the spectra of WaterSpectrum.
 *
 * @param gpu The backend
 */
void box_gpu_spectra_init(
    box_gpu_t *gpu);

/** Release the spectra of WaterSpectrum, their pipelines and placeholder.
 *
 * @param gpu The backend
 */
void box_gpu_spectra_fini(
    box_gpu_t *gpu);

/** Evolve the spectra of WaterSpectrum of a packet to its time and inverse FFT them into their
 * texture arrays with mips, after its scatters and before its targets; a spectrum whose
 * parameters changed generates its initial spectrum first.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_spectra_evolve(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Fill the view layout entry of the slopes of the spectrum of WaterSpectrum.
 *
 * @param entries The entries of the view layout, of which BOX_GPU_SPECTRUM_BINDING is filled
 */
void box_gpu_spectra_layout(
    WGPUBindGroupLayoutEntry *entries);

/** Fill the view group entry of the slopes of the spectrum of WaterSpectrum of the scene of a
 * view, the placeholder without one.
 *
 * @param gpu The backend
 * @param v The view, NULL for none
 * @param entries The entries of the view group, of which BOX_GPU_SPECTRUM_BINDING is filled
 */
void box_gpu_spectra_bindings(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    WGPUBindGroupEntry *entries);

/** Write the record of the spectrum of WaterSpectrum of the scene of a view into its uniforms,
 * a zero record without one.
 *
 * @param gpu The backend
 * @param v The view
 * @param u The uniforms
 */
void box_gpu_spectra_uniforms(
    const box_gpu_t *gpu,
    const box_render_view_t *v,
    box_gpu_view_uniforms_t *u);

/** Create the layouts and placeholders of the fields of WaterRipples.
 *
 * @param gpu The backend
 */
void box_gpu_ripples_init(
    box_gpu_t *gpu);

/** Release the fields of WaterRipples, their pipelines and placeholders.
 *
 * @param gpu The backend
 */
void box_gpu_ripples_fini(
    box_gpu_t *gpu);

/** Step the fields of WaterRipples of a packet, after its scatters and before its targets:
 * create the fields that are new, free the ones the packet no longer has, clear the cells that
 * entered their windows and run their steps.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_ripples_simulate(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Fill the view layout entries of the heights and the foam of the field of WaterRipples.
 *
 * @param entries The entries of the view layout, of which BOX_GPU_RIPPLES_HEIGHTS_BINDING,
 * BOX_GPU_RIPPLES_FOAM_BINDING and BOX_GPU_RIPPLES_FLOW_BINDING are filled
 */
void box_gpu_ripples_layout(
    WGPUBindGroupLayoutEntry *entries);

/** Fill the view group entries of the heights and the foam of the field of WaterRipples of the
 * scene of a view, the 1x1 zero texture without one.
 *
 * @param gpu The backend
 * @param v The view, NULL for none
 * @param entries The entries of the view group, of which BOX_GPU_RIPPLES_HEIGHTS_BINDING,
 * BOX_GPU_RIPPLES_FOAM_BINDING and BOX_GPU_RIPPLES_FLOW_BINDING are filled
 */
void box_gpu_ripples_bindings(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    WGPUBindGroupEntry *entries);

/** Write the record of the field of WaterRipples of the scene of a view into its uniforms, a
 * zero record without one.
 *
 * @param gpu The backend
 * @param v The view
 * @param u The uniforms of the view
 */
void box_gpu_ripples_uniforms(
    const box_gpu_t *gpu,
    const box_render_view_t *v,
    box_gpu_view_uniforms_t *u);

/** Create the layouts and placeholders of the fields of WaterRipples and the spectra of
 * WaterSpectrum.
 *
 * @param gpu The backend
 */
void box_gpu_water_fields_init(
    box_gpu_t *gpu);

/** Release the fields of WaterRipples and the spectra of WaterSpectrum.
 *
 * @param gpu The backend
 */
void box_gpu_water_fields_fini(
    box_gpu_t *gpu);

/** Fill the view layout entries of the field of WaterRipples and the spectrum of WaterSpectrum.
 *
 * @param entries The entries of the view layout
 */
void box_gpu_water_fields_layout(
    WGPUBindGroupLayoutEntry *entries);

/** Step the fields of WaterRipples and evolve the spectra of WaterSpectrum of a packet, after
 * its scatters and before its targets.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_water_fields_simulate(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Fill the view group entries of the field of WaterRipples and the spectrum of WaterSpectrum
 * of the scene of a view, placeholders without them.
 *
 * @param gpu The backend
 * @param v The view, NULL for none
 * @param entries The entries of the view group
 */
void box_gpu_water_fields_bindings(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    WGPUBindGroupEntry *entries);

/** Write the records of the field of WaterRipples and the spectrum of WaterSpectrum of the
 * scene of a view into its uniforms.
 *
 * @param gpu The backend
 * @param v The view
 * @param u The uniforms
 */
void box_gpu_water_fields_uniforms(
    const box_gpu_t *gpu,
    const box_render_view_t *v,
    box_gpu_view_uniforms_t *u);

#endif

#endif
