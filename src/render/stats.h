/**
 * @file render/stats.h
 * @brief Counters of the render module that the other modules read: the draws, the bake and
 * reflection progress and the pending captures.
 */

#ifndef BOX_RENDER_STATS_H
#define BOX_RENDER_STATS_H

#include "render.h"

/** Counters of the instanced batches of a world, written by the draw extract */
typedef struct box_render_draws_stats_t {
    int32_t batches;            /**< Batches alive */
    int32_t instances;          /**< Static instances in batches */
    int32_t dynamic;            /**< Dynamic instances in batches */
    int32_t impostors;          /**< Instances drawn as the card of an Impostor beyond its
                                 *   distance, one card per instance of its prefab */
    int32_t impostor_batches;   /**< Batches of impostor cards, one per prefab */
    int32_t processed;          /**< Changed entities processed by the last extract */
    int32_t fitted;             /**< Shapes whose TextureFit the last frame computed: those an
                                 *   input of changed and those with DynamicTransform */
    int32_t recorded;           /**< Opaque mesh batches whose record the last extract made: new
                                 *   ones, terrain ones and those whose run, bounds or textures
                                 *   changed; the others send the record of the extract before */
    int32_t scattered;          /**< Instances the last extract sent through the scatter pass */
    int32_t scatters;           /**< Scatters the last extract sent, one per instance page with
                                 *   static changes */
    int32_t pages;              /**< Instance pages alive */
    int64_t page_slots;         /**< Slots the buffers of the instance pages alive hold, of every
                                 *   store: their capacity, not the live instances */
    int64_t page_transform_bytes; /**< Bytes of the transform buffers of the instance pages
                                 *   alive, of every store */
    int64_t page_shading_bytes; /**< Bytes of the shading buffers of the instance pages alive,
                                 *   of every store */
    int64_t page_surface_bytes; /**< Bytes of the surface buffers of the instance pages alive,
                                 *   which only the pages of the meshes with a parametric
                                 *   surface have */
    int64_t page_frame_bytes;   /**< Bytes of the frame buffers of the instance pages alive,
                                 *   which only the pages of the MappingFrame materials have */
    int64_t page_bytes;         /**< Bytes of every buffer of the instance pages alive, the sum
                                 *   of the bytes of the streams */
    int64_t upload_bytes;       /**< Bytes the last extract uploaded into instance buffers, the
                                 *   sum of the bytes of the streams */
    int32_t copies;             /**< GPU copies the last extract sent, one per stream of a batch
                                 *   whose run moved, which copy its instances from its old run */
    int64_t copy_bytes;         /**< Bytes those copies move on the GPU, not uploaded */
    int32_t kept_pages;         /**< Page buffers the last extract created again larger, which
                                 *   keep their instances through a GPU copy */
    int64_t kept_bytes;         /**< Bytes of instances those buffers keep, not uploaded */
    int64_t transform_bytes;    /**< Bytes the last extract uploaded into the transform streams:
                                 *   the runs of batches whose transforms upload (every frame for
                                 *   DynamicTransform) and the scatter segments of moved slots */
    int64_t shading_bytes;      /**< Bytes the last extract uploaded into the shading streams:
                                 *   the runs of batches whose shading uploads (every frame
                                 *   for DynamicMaterial) and scatter segments of materials */
    int64_t surface_bytes;      /**< Bytes the last extract uploaded into the surface streams
                                 *   of the mesh pages with parametric surfaces, runs and
                                 *   scatter segments, only when a ShapeMesh changed */
    int64_t frame_bytes;        /**< Bytes the last extract uploaded into the frame streams of
                                 *   the pages of the MappingFrame materials, runs and scatter
                                 *   segments, when a transform or a frame changed */
    int32_t clips;              /**< ClipChildren elements in the clip buffer */
    int32_t runs;               /**< Runs of consecutive 2D slots of the order, the draws of
                                 *   the ordered 2D shapes before a view splits them: a shadow
                                 *   in another batch than its element breaks a run */
    int32_t box_shadows;        /**< Shadows of 2D shapes (BoxShadow) drawn */
    int64_t clip_bytes;         /**< Bytes the last extract uploaded into the clip buffer */
    int32_t materials;          /**< Slots of the material table alive, slot 0 included */
    int64_t material_bytes;     /**< Bytes of the material table the last extract uploaded */
} box_render_draws_stats_t;

/** Read the counters of the instanced batches of a world.
 *
 * @param world The world
 * @param stats Receives the counters
 */
void box_render_draws_stats(
    const ecs_world_t *world,
    box_render_draws_stats_t *stats);

/** Get the probes left to bake in the volumes whose bake can progress and has not settled.
 *
 * A volume can progress when its settings are valid, its budget_ms is positive, its
 * LightBake.compute is true, a view of its scene was in the packet of the last frame and the
 * GPU backend renders; a volume that cannot progress counts nothing.
 *
 * A volume settles when it first converges after it was filled, or when a bake completes
 * after a light, ambient or environment change queued every probe, as a time of day does.
 *
 * @param world The world
 * @return Probe captures of every pass not reported yet, those of the probes a change queued
 *         included, 0 when every bake that can progress settled
 */
int32_t box_render_bake_pending(
    const ecs_world_t *world);

/** Frames a light or reflection bake may leave the same probes before a timed run gives up
 * waiting for it */
#define BOX_RENDER_BAKE_STALL (300)

/** What a timed run that waits for the bakes does at a frame */
typedef enum box_render_bake_state_t {
    BoxRenderBakeIdle = 0,  /**< No bake to wait for: none pending, or one given up on */
    BoxRenderBakeBusy,      /**< A bake progresses, keep waiting */
    BoxRenderBakeStalled    /**< A bake left the same probes for BOX_RENDER_BAKE_STALL frames
                             *   and is given up on from this frame */
} box_render_bake_state_t;

/** Progress of the bakes a timed run waits for, zero initialized */
typedef struct box_render_bake_progress_t {
    int32_t left;     /**< Probes the bakes had left when they last progressed */
    int32_t stalled;  /**< Frames since the bakes last progressed */
} box_render_bake_progress_t;

/** Follow the light and reflection bakes that can progress, once per frame, for a timed run
 * that waits until they settle. A bake given up on is waited for again once it progresses.
 *
 * @param world The world
 * @param progress The progress, kept between frames
 * @return Whether to wait for the bakes
 */
box_render_bake_state_t box_render_bake_progress(
    const ecs_world_t *world,
    box_render_bake_progress_t *progress);

/** Get the reflection probes left to capture in the scenes whose captures can progress and
 * have not settled.
 *
 * Captures can progress when the resolution is valid, budget_ms is positive, a view of the
 * scene was in the packet of the last frame and the GPU backend renders.
 *
 * Once its light bake settled or stopped computing, a scene settles when it first converges, or
 * when every resident probe has a capture after a light, ambient, environment or bake change
 * queued every probe.
 *
 * @param world The world
 * @return Resident probes without a capture of what they show now, 0 when every scene that
 *         can progress settled
 */
int32_t box_render_reflect_pending(
    const ecs_world_t *world);

/** Get the number of captures that were requested and not yet added to a packet.
 *
 * @param world The world
 * @return The number of queued captures
 */
int32_t box_render_captures_pending(
    const ecs_world_t *world);

#endif
