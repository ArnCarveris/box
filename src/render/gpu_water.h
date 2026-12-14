/**
 * @file render/gpu_water.h
 * @brief Water fields of the webgpu backend: the registry of the fields of WaterRipples
 * (gpu_ripples.c) and the spectra of WaterSpectrum (gpu_spectrum.c), and the functions of each
 * kind behind box_gpu_water_fields_* (gpu_water.c).
 */

#ifndef BOX_RENDER_GPU_WATER_H
#define BOX_RENDER_GPU_WATER_H

#include "gpu.h"
#include "packet_water.h"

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

/** Mips of a texture array of the largest resolution, log2 of
 * BOX_MATERIAL_SPECTRUM_RESOLUTION_MAX plus one */
#define BOX_GPU_SPECTRUM_MIPS (9)

/** Params of water_spectrum.wgsl */
typedef struct box_gpu_spectrum_params_t {
    uint32_t grid[4];               /**< Texels per side, cascades, log2 of the texels per
                                     *   side, 1 to transform the initial spectrum as is */
    uint32_t seed[4];               /**< Seed, three unused */
    float sizes[4];                 /**< World units of the tile of each cascade, time */
    float cuts[4];                  /**< Wave numbers between the cascades */
    float wind[4];                  /**< Wind direction X and Z, wind speed, directionality */
    float shape[4];                 /**< Amplitude, three unused */
} box_gpu_spectrum_params_t;

/** The spectrum members of View of view.wgsl (spectrum_a, spectrum_b, spectrum_c) */
typedef struct box_gpu_spectrum_record_t {
    float a[4];                     /**< World XZ offset of the tiles, detail, height scale */
    float b[4];                     /**< 1 / world units of the tile of each cascade, unused */
    uint32_t c[4];                  /**< Cascades, 0 without a spectrum, three unused */
} box_gpu_spectrum_record_t;

/** A spectrum of the backend */
typedef struct box_gpu_spectrum_t {
    box_gpu_water_entry_t entry;    /**< Owner of the WaterSpectrum and scene root of the
                                     *   shapes, the key */
    uint32_t resolution;            /**< Texels per side */
    uint32_t cascades;              /**< Layers of the texture array */
    uint32_t mips;                  /**< Mips of the texture array */
    uint32_t revision;              /**< Revision of the initial spectrum in the buffer */
    bool generated;                 /**< The initial spectrum of revision was drawn */
    bool evolved;                   /**< The texture array holds the waves of a frame */
    WGPUBuffer params;              /**< box_gpu_spectrum_params_t, uniform */
    WGPUBuffer initial;             /**< h0(k) and h0(-k) of every texel, vec4f */
    WGPUBuffer transformed;         /**< The rows transformed, vec4f per texel */
    WGPUTexture texture;            /**< The texture array */
    WGPUTextureView view;           /**< Its 2D array view of every mip, which the views bind */
    WGPUTextureView levels[BOX_GPU_SPECTRUM_MIPS]; /**< 2D array view of each mip */
    WGPUBindGroup group;            /**< Group of the spectrum, rows and columns passes */
    WGPUBindGroup mip_groups[BOX_GPU_SPECTRUM_MIPS]; /**< mip_groups[l] reads levels[l - 1] and
                                     *   writes levels[l], from 1 */
    box_gpu_spectrum_record_t record; /**< Record the views of its scene take */
} box_gpu_spectrum_t;

/** Pipelines, layouts and placeholder of the spectra of WaterSpectrum */
struct box_gpu_spectra_t {
    WGPUBindGroupLayout layout;     /**< Params, initial, transformed, mip 0 written */
    WGPUPipelineLayout pipeline_layout; /**< Pipeline layout of the spectrum, rows and columns
                                     *   passes */
    WGPUBindGroupLayout mip_layout; /**< Mip read, mip written */
    WGPUPipelineLayout mip_pipeline_layout; /**< Pipeline layout of the mip pass */
    box_gpu_compute_set_t pipelines; /**< Pipeline of each box_gpu_spectrum_pass_t */
    WGPUTextureView none_view;      /**< One texel zero array of one layer, bound by views
                                     *   without a spectrum */
    box_gpu_water_registry_t spectra; /**< box_gpu_spectrum_t by owner and scene */
};

/** Release the buffers, textures and groups of a spectrum.
 *
 * @param f The spectrum
 */
void box_gpu_spectrum_release(
    box_gpu_spectrum_t *f);

/** Make the compute pipelines match the shader; the previous ones stay until every new one
 * exists.
 *
 * @param gpu The backend
 * @return Whether they exist
 */
bool box_gpu_spectra_pipelines(
    box_gpu_t *gpu);

/** Create the buffers, the texture array and the groups of a spectrum of a size.
 *
 * @param gpu The backend
 * @param f The spectrum, released first
 * @param resolution Texels per side, a power of two
 * @param cascades Layers
 */
void box_gpu_spectrum_create(
    box_gpu_t *gpu,
    box_gpu_spectrum_t *f,
    uint32_t resolution,
    uint32_t cascades);

/** Fill the params of a record of a packet.
 *
 * @param rec The record
 * @param raw Whether the passes transform the initial spectrum as is
 * @param out The params
 */
void box_gpu_spectrum_params(
    const box_render_water_spectrum_t *rec,
    bool raw,
    box_gpu_spectrum_params_t *out);

/** Record the passes that transform a spectrum into its texture array: the initial spectrum
 * when asked, the rows, the columns and the mips.
 *
 * @param s The state
 * @param pass The compute pass
 * @param f The spectrum
 * @param generate Whether to draw the initial spectrum first
 */
void box_gpu_spectrum_dispatch(
    const box_gpu_spectra_t *s,
    WGPUComputePassEncoder pass,
    const box_gpu_spectrum_t *f,
    bool generate);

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

/** The ripple members of View of view.wgsl (ripple_a, ripple_b, ripple_c) */
typedef struct box_gpu_ripple_record_t {
    float a[4];                     /**< World XZ of the window corner, 1 / cell, strength */
    float b[4];                     /**< World Y of the Water, tolerance, border cells, cell */
    uint32_t c[4];                  /**< Resolution, texel of the window corner X and Z, 1 for a
                                     *   field */
} box_gpu_ripple_record_t;

/** What the flow pass of a field reads besides its rectangles: while it is the same the
 * velocity texture is */
typedef struct box_gpu_ripple_flow_key_t {
    uint32_t resolution;            /**< Cells per side */
    int32_t origin[2];              /**< Texel of the window corner */
    float velocity[2];              /**< Velocity of the frame */
    float cell;                     /**< World units of a cell */
    bool valid;                     /**< The velocity texture was written */
} box_gpu_ripple_flow_key_t;

/** A field of the backend */
typedef struct box_gpu_ripple_field_t {
    box_gpu_water_entry_t entry;    /**< Water entity and its scene root, the key */
    uint32_t resolution;            /**< Cells per side */
    WGPUTexture textures[2];        /**< The two height textures */
    WGPUTextureView views[2];       /**< Their views */
    WGPUTexture foam[2];            /**< The two foam textures, foam[k] goes with textures[k] */
    WGPUTextureView foam_views[2];  /**< Their views */
    WGPUTexture velocity;           /**< rgba32float velocity of the water of every cell: world
                                     *   velocity (xy) and velocity relative to the frame (zw) */
    WGPUTextureView velocity_view;  /**< Its view */
    WGPUTexture scratch;            /**< r32float texture the advect pass writes into */
    WGPUTextureView scratch_view;   /**< Its view */
    box_gpu_ripple_record_t record; /**< Record the views of its scene take */
    WGPUBindGroup groups[2];        /**< Group k reads textures[k] and foam[k] and writes the
                                     *   others, for the frame */
    WGPUBindGroup flow_group;       /**< Group of the flow pass, for the frame */
    WGPUBindGroup advect[4];        /**< Group k advects textures[0], textures[1], foam[0] or
                                     *   foam[1] into the scratch texture, for the frame */
    WGPUBindGroup settle[4];        /**< Group k copies the scratch texture back into the
                                     *   texture of advect[k], for the frame */
    uint32_t groups_serial;         /**< Serial of the buffers of the state the groups bind */
    bool flat;                      /**< The heights and the foam are zero in every cell, which
                                     *   the steps without a source keep, so none is recorded */
    float height_bound;             /**< Estimate of the largest height of a cell: what the
                                     *   sources added, less what the steps since damped */
    float foam_bound;               /**< The same for the foam, at most 1 */
    box_gpu_ripple_flow_key_t flow_key; /**< What the velocity texture was written from */
    ecs_vec_t flow_rects;           /**< box_render_ripple_flow_t it was written from */
    int32_t current;                /**< Texture of the latest heights */
    int32_t origin[2];              /**< Texel of the window corner */
    float corner[2];                /**< World XZ of the window corner */
    float cell;                     /**< World units of a cell */
    float height;                   /**< World Y of the Water */
} box_gpu_ripple_field_t;

/** Layouts, pipelines, frame buffers and fields of WaterRipples */
struct box_gpu_ripples_t {
    WGPUBindGroupLayout layout;     /**< Current, previous, step, sources, foam current, foam
                                     *   next */
    WGPUPipelineLayout pipeline_layout; /**< Pipeline layout of the passes */
    WGPUBindGroupLayout flow_layout; /**< Step, rectangles, velocity written */
    WGPUPipelineLayout flow_pipeline_layout; /**< Pipeline layout of the flow pass */
    WGPUBindGroupLayout advect_layout; /**< Step, texture read, texture written, velocity */
    WGPUPipelineLayout advect_pipeline_layout; /**< Pipeline layout of advect and settle */
    box_gpu_compute_set_t pipelines; /**< Pipeline of each box_gpu_ripple_pass_t */
    WGPUBuffer steps;               /**< Step uniforms of the frame */
    uint64_t steps_size;            /**< Bytes of the step buffer */
    WGPUBuffer sources;             /**< box_render_ripple_source_t of the frame */
    uint64_t sources_size;          /**< Bytes of the source buffer */
    WGPUBuffer flows;               /**< box_render_ripple_flow_t of the frame */
    uint64_t flows_size;            /**< Bytes of the rectangle buffer */
    uint32_t buffers_serial;        /**< Times one of the three buffers was created, which the
                                     *   groups of the fields compare */
    WGPUTextureView none_view;      /**< One texel zero r32float, bound by views without a
                                     *   field */
    WGPUTextureView none_flow_view; /**< One texel zero rgba32float, the velocity of views
                                     *   without a field */
    box_gpu_water_registry_t fields; /**< box_gpu_ripple_field_t by Water and scene */
    ecs_vec_t step_data;            /**< box_gpu_ripple_step_t, one per stride, of the frame */
    ecs_vec_t dispatches;           /**< box_gpu_ripple_dispatch_t of the frame */
};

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
