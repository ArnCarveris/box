/**
 * @file render/render_backend.h
 * @brief Backend statistics, readbacks and test hooks of the null and GPU render backends.
 *
 * Included by render.h; the functions are safe to call from the main thread.
 */

#ifndef BOX_RENDER_BACKEND_H
#define BOX_RENDER_BACKEND_H

#include "render_packet.h"
#include "packet_atmosphere.h"

/** Packets in a row without staged copies after which the GPU backend releases the staging
 * buffer of the copies, and the packets after which it shrinks that buffer to what the largest
 * staged copies of a packet among them needed */
#define BOX_RENDER_COPY_STAGING_FRAMES (60)

/** Commands the GPU backend recorded through the webgpu API, added up since it was created */
typedef struct box_render_gpu_api_t {
    int64_t render_passes;      /**< Render passes begun */
    int64_t compute_passes;     /**< Compute passes begun */
    int64_t pipelines;          /**< Pipelines set in passes and bundles */
    int64_t bind_groups;        /**< Bind groups set in passes and bundles */
    int64_t buffer_binds;       /**< Vertex and index buffers set in passes and bundles */
    int64_t draws;              /**< Draw calls of every kind, direct and indirect */
    int64_t triangles;          /**< Vertices of the direct draws times their instances, over
                                 *   3; the triangles of indirect draws are read back */
    int64_t dispatches;         /**< Compute dispatches of every kind */
    int64_t workgroups;         /**< Workgroups of the direct dispatches */
    int64_t copies;             /**< Copies between buffers and textures in command encoders */
    int64_t copy_bytes;         /**< Bytes of the copies between buffers */
    int64_t writes;             /**< Buffer and texture writes on the queue */
    int64_t write_bytes;        /**< Bytes of the writes on the queue */
    int64_t submits;            /**< Submits on the queue */
    int64_t command_buffers;    /**< Command buffers submitted */
    int64_t bundles;            /**< Render bundles executed */
} box_render_gpu_api_t;

/** What a buffer the GPU backend maps for reading on the main thread is for */
typedef enum box_render_map_purpose_t {
    BOX_RENDER_MAP_OTHER,       /**< Stats, timestamps and the counts of passes */
    BOX_RENDER_MAP_TEXTURE,     /**< A TextureReadback of a texture graph */
    BOX_RENDER_MAP_PLACEMENT,   /**< The records of GPU placement jobs */
    BOX_RENDER_MAP_LIGHT,       /**< The light clusters */
    BOX_RENDER_MAP_CAPTURE,     /**< A capture of an image */
    BOX_RENDER_MAP_INSPECT,     /**< A buffer read back for inspection or a test */
    BOX_RENDER_MAP_PURPOSES     /**< Number of purposes */
} box_render_map_purpose_t;

/** Counters of the GPU backend that a publish adds to: totals since it was created, and what is
 * alive, kept by adding what was created and subtracting what was released. Every member is an
 * int64_t, so the counters add up as one array. */
typedef struct box_render_gpu_counters_t {
    int64_t targets;            /**< Targets alive */
    int64_t created;            /**< Targets created */
    int64_t configured;         /**< Times a target was configured, creation included */
    int64_t destroyed;          /**< Targets released */
    int64_t frames;             /**< Target frames rendered */
    int64_t captures;           /**< PNG files written */
    int64_t errors;             /**< Device errors and failed captures */
    int64_t shaders;            /**< Shader modules alive */
    int64_t compiles;           /**< Shader modules compiled */
    int64_t pipelines;          /**< Render and compute pipelines created */
    int64_t pipelines_building; /**< Pipelines whose creation is in progress in the background,
                                 *   until their outcome is delivered at the start of a packet */
    int64_t shader_errors;      /**< Shader modules that failed to compile */
    int64_t meshes;             /**< Meshes alive */
    int64_t buffers;            /**< Buffers alive */
    int64_t passes;             /**< View passes rendered */
    int64_t draws;              /**< Draw calls recorded, those of the depth prepasses
                                 *   excluded */
    int64_t prepasses;          /**< Depth prepass render passes recorded, of the lit views
                                 *   that draw opaque meshes: one per frame, two for a view
                                 *   that culls by occlusion */
    int64_t prepass_draws;      /**< Draw calls recorded in the depth prepasses */
    int64_t debug_passes;       /**< Debug render passes recorded, one per frame of each view
                                 *   that draws a debug item (View.debug), after its effects;
                                 *   their draw calls count among draws */
    int64_t outline_passes;     /**< Outlines drawn, one per frame of each view whose
                                 *   ViewOutline has mesh instances: a mask pass and a pass over
                                 *   its image, whose draw calls count among draws */
    int64_t fog_volumes;        /**< Fog volumes drawn, one per volume of a view in each frame
                                 *   it injects into its froxel grid; the apply draw calls of
                                 *   the grids count among draws */
    int64_t fog_dispatches;     /**< Compute dispatches of the froxel grids of the fog volumes,
                                 *   inject and integrate: two per frame of a view with volumes
                                 *   however many it has */
    int64_t star_fields;        /**< Star fields drawn, one per StarField of a view in each
                                 *   frame it renders; their draw calls count among draws */
    int64_t sky_views;          /**< Sky view LUTs of views rendered, one per frame of a view
                                 *   with a sky that sees the outdoors or whose aerial
                                 *   perspective or fog reads it */
    int64_t backgrounds;        /**< Environment backgrounds drawn, one per frame of a view with
                                 *   a background that sees the outdoors, more through portals */
    int64_t terrain_bakes;      /**< Terrain tiles whose cells of the bake atlas were baked: a
                                 *   new tile, a changed material or a sun that turned */

    int64_t transmission_snapshots; /**< Snapshots recorded for transmission, before the first
                                 *   transmissive draw of a view and each later overlapping one,
                                 *   at most 4, taken when a fragment of their draws shows */
    int64_t transmission_textures; /**< Snapshot textures created for transmission, one per
                                 *   target whose views draw a Transmission shape, again only
                                 *   when its render size changes */
    int64_t forward_passes;     /**< Forward render passes begun for the views: one per frame,
                                 *   two (early and late) for a view that culls by occlusion
                                 *   without a depth prepass.
                                 *
                                 *   Plus a split after each transmission snapshot, one that
                                 *   reads the depth for fog volumes and soft particles and one
                                 *   more when draws follow those.
                                 *
                                 *   Not the depth prepasses, snapshot downsamples, shadow, cull,
                                 *   atmosphere, particle simulation or effect passes. */
    int64_t instance_binds;     /**< Instance bind groups set in the cull, depth prepass,
                                 *   forward, shadow and capture passes, only when the page or
                                 *   surface assets differ from the ones bound last in the pass */
    int64_t data_binds;         /**< Per vertex data streams (Mesh3.data0 to data3) bound in
                                 *   the depth prepass, forward, shadow and capture passes, only
                                 *   when the stream differs from the one bound last */
    int64_t cull_dispatches;    /**< Compute dispatches the cull passes of views recorded:
                                 *   cull_instances, cull_ordered, cull_scan and cull_write,
                                 *   not the pyramid reductions nor the probe capture culls */
    int64_t cull_instance_dispatches; /**< cull_instances dispatches among cull_dispatches */
    int64_t scatters;           /**< Scatter dispatches recorded */
    int64_t scattered;          /**< Instances the scatter dispatches copied */
    int64_t probes;             /**< Probes captured */
    int64_t cull_ns;            /**< GPU time of the cull passes of views the GPU profile
                                 *   measured, 0 without timestamp queries */
    int64_t cull_passes;        /**< Cull passes whose GPU time cull_ns holds */
    int64_t atmosphere_luts;    /**< Atmospheres whose transmittance and multi scattering LUTs
                                 *   exist */
    int64_t atmosphere_views;   /**< Views and targets whose sky view and aerial perspective
                                 *   exist */
    int64_t atmosphere_builds;  /**< Times the LUTs of an atmosphere were built */
    int64_t cloud_dome_rows;    /**< Rows of the cloud domes of the views made, the passes that
                                 *   light the cloud layers of a sky */
    int64_t atmosphere_ns[BOX_RENDER_ATMOS_PASSES]; /**< GPU time of each atmosphere pass the
                                 *   GPU profile measured, by box_render_atmos_pass_t, 0 without
                                 *   timestamp queries */
    int64_t atmosphere_passes[BOX_RENDER_ATMOS_PASSES]; /**< Passes whose GPU time
                                 *   atmosphere_ns holds */
    int64_t grass_passes;       /**< Compute passes of the grass blades: per frame one per lit
                                 *   view with a Grass, one after the depth pyramid of an
                                 *   occlusion culled view, and those for light tiles */
    int64_t grass_ns;           /**< GPU time of the grass compute passes and of the passes that
                                 *   draw the blades into the shadows the GPU profile measured,
                                 *   0 without timestamp queries */
    int64_t grass_timed;        /**< Grass passes whose GPU time grass_ns holds */
    int64_t grass_cascades;     /**< Cascades of the directional light the grass blades cast
                                 *   into, one per pass that drew them */
    int64_t grass_tiles;        /**< Spot and point light tiles the grass blades cast into */
    int64_t grass_generated[BOX_GRASS_LODS]; /**< Blades of the caches within the distance of
                                 *   the patches the views saw, per level of detail, read back */
    int64_t grass_drawn[BOX_GRASS_LODS]; /**< Blades of those the views drew per level of
                                 *   detail, read back */
    int64_t grass_culled_patches; /**< Patches in the frustum of a view that culls by
                                 *   occlusion that drew no blades as they were behind its
                                 *   depth pyramid, read back */
    int64_t grass_culled_blades; /**< Blades in the frustum of such a view dropped as they were
                                 *   behind it, read back */
    int64_t grass_built_patches; /**< Patches the caches of the grass blades made, read back,
                                 *   of every packet up to the last readback */
    int64_t grass_built_blades; /**< Blades of those patches, read back */
    int64_t grass_reads;        /**< Packets whose blades the grass counts hold: those
                                 *   rendered while box_render_gpu_options_t.stats_detail or GPU
                                 *   timing is on */
    int64_t shadow_tiles;       /**< Shadow atlas tiles rendered */
    int64_t shadow_reused;      /**< Shadow atlas tiles kept from an earlier frame instead of
                                 *   rendered */
    int64_t shadow_passes;      /**< Shadow atlas render passes recorded, none in a frame that
                                 *   renders no tile */
    int64_t shadow_draws;       /**< Draw calls recorded in the shadow passes of the cascades
                                 *   and the atlas tiles, not those of the probe captures; a
                                 *   point light tile draws each caster draw once per octant */
    int64_t shadow_cascades;    /**< Cascades of views whose cache of static casters rendered
                                 *   whole */
    int64_t shadow_cascades_kept; /**< Cascades of views that kept their cache of static
                                 *   casters, rendering at most the strips and regions that
                                 *   changed */
    int64_t copies_direct;      /**< Copies between buffers (box_render_copy_t) that went from
                                 *   their source buffer straight into their destination */
    int64_t copies_staged;      /**< Copies between buffers that went through the staging
                                 *   buffer: within one buffer, or reading a range another copy
                                 *   of their packet writes */
    int64_t blend_arrays;       /**< Texture arrays of the TextureBlend layers alive */
    int64_t blend_builds;       /**< Times such an array was built */
    int64_t cluster_resizes;    /**< Times the cluster buffer of a view was created again with
                                 *   another size, its first creation included */
    int64_t texture_graph_evaluations; /**< Evaluations of texture graphs recorded */
    int64_t texture_graph_dispatches; /**< Stage dispatches of texture graphs recorded */
    int64_t texture_graph_texels; /**< Texels the stage dispatches computed */
    int64_t texture_graph_ns;   /**< GPU time of the texture graph evaluations read back, 0
                                 *   without timestamp queries */
    int64_t texture_graph_timed; /**< Packets of evaluations whose GPU time texture_graph_ns
                                 *   holds */
    int64_t texture_graph_blends; /**< Crossfades of key images of interpolated texture graphs
                                 *   recorded */
    int64_t texture_graph_reads; /**< Texture graph readbacks delivered */
    int64_t texture_graph_hits; /**< Stages of texture graphs whose value the cache had, so
                                 *   they were not dispatched; not the stages of an animated
                                 *   update that kept the values the graph held */
    int64_t texture_graph_misses; /**< Stages of texture graphs whose value the cache did not
                                 *   have, dispatched into a new entry */
    int64_t texture_graph_evictions; /**< Cached values evicted to keep the budget */
    int64_t texture_graph_updates; /**< Evaluations of animated texture graphs that only
                                 *   updated them over time, also counted in
                                 *   texture_graph_evaluations */
    int64_t texture_graph_visits; /**< Texture graphs the packets looked at: changed ones,
                                 *   live ones (animated, or sampling a target or live graph)
                                 *   and after an image write those sampling textures */
    int64_t terrain_height_scans; /**< Packets that walked their terrain tiles for heights and
                                 *   masks to copy: the ones whose tiles differ from those of
                                 *   the packet before, or that follow a texture or mesh change */
    int64_t ripple_dispatches;  /**< Compute dispatches of the fields of WaterRipples: none for
                                 *   a field that is flat and has no source, but the one that
                                 *   writes its velocities when its window or its flow changed */
    int64_t packets;            /**< Packets rendered */
    int64_t view_triangles;     /**< Triangles the indirect draws of views drew after culling,
                                 *   read back while box_render_gpu_options_t.stats_detail is on */
    int64_t shadow_triangles;   /**< Triangles the indirect draws of shadow cascades drew after
                                 *   culling, read back like view_triangles */
    int64_t triangle_reads;     /**< Frames whose triangles view_triangles and
                                 *   shadow_triangles hold */
    int64_t packet_resources;   /**< Resource creates, updates and destroys of the packets */
    int64_t packet_uploads;     /**< Uploads of the packets */
    int64_t packet_scatters;    /**< Scatters of the packets */
    int64_t packet_copies;      /**< Copies between buffers of the packets */
    int64_t packet_composes;    /**< Composes of the packets */
    int64_t packet_batches;     /**< Batches of the packets */
    int64_t packet_views;       /**< Views of the packets */
    int64_t packet_bytes;       /**< Bytes of data the resources and uploads of the packets
                                 *   point into */
    int64_t maps[BOX_RENDER_MAP_PURPOSES]; /**< Buffers mapped for reading, by purpose
                                 *   (box_render_map_purpose_t) */
    int64_t pcg_batches;        /**< Batches of GPU placement jobs recorded */
    int64_t pcg_jobs;           /**< GPU placement jobs recorded */
    int64_t pcg_dispatches;     /**< Compute dispatches of the GPU placement batches */
    int64_t pcg_reads;          /**< Batches of GPU placement whose records were read back */
    int64_t pcg_ns;             /**< GPU time of the GPU placement passes the GPU profile
                                 *   measured, 0 without timestamp queries */
    int64_t pcg_timed;          /**< GPU placement passes whose GPU time pcg_ns holds */
    int64_t placed_draws;       /**< Indirect draw calls of the batches of placed records
                                 *   (box_render_batch_t.placed) and pooled draws recorded in the
                                 *   view, prepass and shadow passes, a pooled draw counted once */
    int64_t pooled_draws;       /**< Pooled draws among them (box_gpu_cull_pool_t) */
    int64_t pooled_runs;        /**< Draws of a batch or a level of one that the pooled draws
                                 *   drew instead of a draw call each */
    box_render_gpu_api_t api;   /**< Commands recorded through the webgpu API */
} box_render_gpu_counters_t;

/** Block compression of the texture arrays of the palettes of terrains */
typedef enum box_render_texture_codec_t {
    BOX_RENDER_CODEC_AUTO,      /**< BC where the device has it, else ASTC, else none */
    BOX_RENDER_CODEC_NONE,      /**< Uncompressed: RGBA8 albedo and ORMH, RG8 normal */
    BOX_RENDER_CODEC_BC,        /**< BC7 albedo, BC3 ORMH, BC5 normal */
    BOX_RENDER_CODEC_ASTC       /**< ASTC 4x4: RGB albedo, RGBA ORMH, two plane normal */
} box_render_texture_codec_t;

/** Values of the GPU backend that a publish copies: what it holds now and what it did last */
typedef struct box_render_gpu_gauges_t {
    int64_t impostor_frame;     /**< Frame of the impostor update */
    int64_t impostor_retry;     /**< Impostor updates waiting for a retry */
    int32_t width;              /**< Width of the last configured target */
    int32_t height;             /**< Height of the last configured target */
    int32_t render_width;       /**< Render width of the last configured target */
    int32_t render_height;      /**< Render height of the last configured target */
    int32_t fog_grid[3];        /**< Cells across, cells down and slices of the last froxel
                                 *   grid injected, 0 before the first */
    int32_t cull_page_slots;    /**< Most visible slots one cull page held in the last
                                 *   packet, 0 when it culled nothing; at most the cull window
                                 *   unless one draw needs more */
    int64_t copy_staging;       /**< Bytes of the staging buffer of the copies now, 0 while it
                                 *   is released (BOX_RENDER_COPY_STAGING_FRAMES) */
    int64_t copy_staging_peak;  /**< Most bytes copy_staging held at a publish */
    int64_t blend_bytes;        /**< Bytes of the texture arrays of the TextureBlend layers now,
                                 *   with their mip levels */
    int64_t palette_bytes;      /**< Bytes of the texture arrays of the palettes now, part of
                                 *   blend_bytes */
    box_render_texture_codec_t palette_codec; /**< Codec the palette arrays were last built
                                 *   with */
    int64_t terrain_cache_bytes; /**< Bytes of the pools of the material caches of the terrains
                                 *   now */
    box_render_texture_codec_t terrain_cache_codec; /**< Codec the pool of the last material
                                 *   cache made was compressed with */
    int32_t terrain_cache_wanted; /**< Pages the material caches wanted in the last packet */
    int32_t terrain_cache_baked; /**< Pages they baked in it */
    int32_t terrain_cache_budget; /**< Pages their budget of GPU time allowed in it, or every
                                 *   page they wanted in a packet that does not spread its work */
    int32_t terrain_cache_pinned; /**< Pages of their pinned levels that were not resident at
                                 *   the start of it, baked whatever the budget */
    float terrain_cache_page_ms; /**< Milliseconds of the GPU a page bake takes, measured with
                                 *   timestamps, else an estimate */
    float terrain_cache_fixed_ms; /**< Milliseconds of the GPU the page bakes of a packet take
                                 *   besides their pages, measured, else an estimate */
    int64_t cluster_entries;    /**< Light and probe index entries the cluster buffers of the
                                 *   views hold together now */
    int32_t texture_graphs;     /**< Texture graphs alive */
    int32_t texture_graph_programs; /**< Generated stage programs graphs use, shared by the
                                 *   graphs of one structure; idle programs kept for a graph of
                                 *   their structure are not counted */
    int64_t texture_graph_pool_bytes; /**< Bytes of the pooled intermediate textures now */
    int64_t texture_graph_key_bytes; /**< Bytes of the key images of the interpolated texture
                                 *   graphs now */
    int64_t texture_graph_cached_bytes; /**< Bytes of the cached values now, in use or not */
    int32_t texture_graph_cached; /**< Cached values now */
    int32_t pipelines_cached;   /**< Pipelines in the pipeline cache now, built or building */
} box_render_gpu_gauges_t;

/** Counters and gauges of the GPU backend, published by its render thread */
typedef struct box_render_gpu_stats_t {
    box_render_gpu_counters_t count; /**< Counters, added up since the backend was created */
    box_render_gpu_gauges_t gauge; /**< Gauges, as they were at the last publish */
} box_render_gpu_stats_t;

/** GPU time of the probe captures the GPU backend measured since the last time it was taken */
typedef struct box_render_bake_timing_t {
    int32_t probes;             /**< Probes the measured capture batches held */
    double ms;                  /**< Milliseconds the GPU spent on them */
    bool measured;              /**< The device measures with timestamp queries */
} box_render_bake_timing_t;

/** A probe the GPU backend captured, reported back to the main thread */
typedef struct box_render_bake_result_t {
    uint32_t volume;            /**< Handle of the volume */
    uint32_t generation;        /**< Generation of the bake batch of the probe */
    int32_t pass;               /**< Pass of the bake batch of the probe */
    uint32_t probe;             /**< Index of the probe in the volume */
} box_render_bake_result_t;

/** Take the probes the GPU backend of a world captured since the last call.
 *
 * A probe of a packet that was rendered and is not among them was not captured.
 *
 * @param world The world
 * @param out Receives box_render_bake_result_t
 * @return Whether the world renders with the GPU backend
 */
bool box_render_gpu_bake_captured(
    ecs_world_t *world,
    ecs_vec_t *out);

/** Take the GPU time of the probe captures the GPU backend of a world measured.
 *
 * Timestamps are read back without waiting, so a measurement arrives a few frames after its
 * captures. Without timestamp queries the time from recording until the queue reports the work
 * done is measured on the CPU instead, which includes waits and errs on the expensive side.
 *
 * @param world The world
 * @param out Receives the time, zero when nothing arrived
 * @return Whether the world renders with the GPU backend
 */
bool box_render_gpu_bake_timing(
    ecs_world_t *world,
    box_render_bake_timing_t *out);

/** Take the reflection probes the GPU backend of a world captured since the last call.
 *
 * Each result has the texture handle as volume, the ticket of the probe as generation and its
 * slot as probe. A probe of a packet that was rendered and is not among them was not captured.
 *
 * @param world The world
 * @param out Receives box_render_bake_result_t
 * @return Whether the world renders with the GPU backend
 */
bool box_render_gpu_reflect_captured(
    ecs_world_t *world,
    ecs_vec_t *out);

/** Take the GPU time of the reflection captures the GPU backend of a world measured, as
 * box_render_gpu_bake_timing does for the probe captures.
 *
 * @param world The world
 * @param out Receives the time, zero when nothing arrived
 * @return Whether the world renders with the GPU backend
 */
bool box_render_gpu_reflect_timing(
    ecs_world_t *world,
    box_render_bake_timing_t *out);

/** vec4 of a probe of a BOX_RENDER_VOLUME on the GPU, which stores irradiance as ZH3 (Roughton
 * et al., "ZH3: Quadratic Zonal Harmonics"): (E0, z.r), (E1, z.g), (E2, z.b), (E3, 0), with L2
 * bands 0 and 1 and z the zonal band 2 coefficient along the axis of the band 1 luminance */
#define BOX_RENDER_ZH3_VECTORS (4)

/** Length of the luminance of band 1 below which a ZH3 probe takes +z as its axis */
#define BOX_RENDER_ZH3_AXIS_EPSILON (1e-8f)

/** What the cull pass of a view tested and kept in the last target the GPU backend rendered */
typedef struct box_render_cull_stats_t {
    int32_t tested;             /**< Instances the view tested */
    int32_t visible;            /**< Instances the view draws */
    int32_t casters_tested;     /**< Shadow casters tested, summed over the cascades */
    int32_t casters_visible;    /**< Shadow casters drawn, summed over the cascades */
    int32_t skipped;            /**< Batches the view did not draw by their bounds
                                 *   (CullSettings.bounds), whose instances count as tested */
    int32_t casters_skipped;    /**< Batches the cascades did not draw by their bounds, summed */
    int64_t indices;            /**< Indices the view draws: the index count of the mesh of the
                                 *   level each visible instance draws at, summed */
    int64_t casters_indices;    /**< Indices the cascades draw, summed */
    int32_t levels[BOX_LOD_LEVELS_MAX]; /**< Visible instances the view draws at each level of
                                 *   detail (LodSettings), all at level 0 without levels */
    int32_t casters_levels[BOX_LOD_LEVELS_MAX]; /**< Casters drawn at each level, summed over
                                 *   the cascades */
} box_render_cull_stats_t;

/** The culling of a view the GPU backend read back, for its CullStatus */
typedef struct box_render_cull_status_t {
    ecs_entity_t view;          /**< Entity with the View */
    CullStatus status;          /**< The counts */
} box_render_cull_status_t;

/** Packet ring between the main thread and the consumer of the packets */
typedef struct box_render_ring_t box_render_ring_t;

/** Outcome of the first evaluation of a graph the GPU backend received, or why it failed */
typedef struct box_render_texture_graph_result_t {
    uint32_t handle;            /**< Texture handle of the graph */
    uint32_t serial;            /**< Serial of the graph (box_render_texture_graph_t) */
    int32_t node;               /**< Index of the node an error came from, -1 for none */
    char *error;                /**< Why the graph failed, NULL when its image was written,
                                 *   freed by the caller */
} box_render_texture_graph_result_t;

/** Take the outcomes of the texture graphs the GPU backend of a world evaluated or failed since
 * the last call, oldest first.
 *
 * @param world The world
 * @param out Receives box_render_texture_graph_result_t
 * @return Whether the world renders with the GPU backend
 */
bool box_render_gpu_texture_graph_results(
    ecs_world_t *world,
    ecs_vec_t *out);

/** A readback of a texture graph that the GPU backend delivered */
typedef struct box_render_texture_read_t {
    ecs_entity_t texture;       /**< Texture entity, set by box_render_texture_graph_reads */
    ecs_entity_t node;          /**< Node entity read, 0 for the image; set by
                                 *   box_render_texture_graph_reads */
    uint32_t handle;            /**< Texture handle of the graph */
    int32_t index;              /**< Index of the node read in the compiled graph, -1 for the
                                 *   image */
    uint32_t ticket;            /**< Ticket of the request */
    int32_t width;              /**< Width of the texels */
    int32_t height;             /**< Height of the texels */
    TextureReadbackFormat format; /**< Layout of the texels: the image as stored, a scalar
                                 *   node in R32Float, a vector one in RGBA16Float or, in the
                                 *   world domain, RGBA32Float */
    void *texels;               /**< Texels in rows from the top row, tightly packed in format,
                                 *   NULL when failed, freed by the caller */
} box_render_texture_read_t;

/** Cells over budget of a terrain tile the GPU backend resolved */
typedef struct box_render_terrain_budget_t {
    uint32_t control;           /**< Handle of the control data measured */
    ecs_entity_t tile;          /**< Texture entity of the heights of the tile */
    int32_t cells;              /**< Its cells whose deficit is above BOX_TERRAIN_DEFICIT */
} box_render_terrain_budget_t;

/** Take the cells over budget of the terrain tiles the GPU backend of a world resolved since the
 * last call.
 *
 * @param world The world
 * @param out Receives box_render_terrain_budget_t
 * @return Whether the world renders with the GPU backend
 */
bool box_render_gpu_terrain_budgets(
    ecs_world_t *world,
    ecs_vec_t *out);

/** The control of a terrain tile the GPU backend resolved */
typedef struct box_render_terrain_resolve_t {
    ecs_entity_t tile;          /**< Texture entity of the heights of the tile */
    uint32_t control;           /**< Revision of the control resolved (TerrainTile.control) */
} box_render_terrain_resolve_t;

/** Take the controls of the terrain tiles the GPU backend of a world resolved since the last
 * call. A control is reported once the passes that resolve it are recorded, before any draw
 * that reads it.
 *
 * @param world The world
 * @param out Receives box_render_terrain_resolve_t
 * @return Whether the world renders with the GPU backend, which resolves the controls
 */
bool box_render_gpu_terrain_resolves(
    ecs_world_t *world,
    ecs_vec_t *out);

/** The counters and records of a batch of GPU placement the backend read back (gpu_pcg.c) */
typedef struct box_render_pcg_result_t {
    uint64_t serial;            /**< Serial of the batch */
    uint32_t *words;            /**< Counters and records of its jobs, owned by the receiver, NULL
                                 *   when the batch did not run */
    uint32_t count;             /**< Words */
} box_render_pcg_result_t;

/** Take the results of the batches of GPU placement the backend of a world read back since the
 * last call.
 *
 * @param world The world
 * @param out Receives box_render_pcg_result_t
 * @return Whether the world renders with the GPU backend, which runs the batches
 */
bool box_render_gpu_pcg_results(
    ecs_world_t *world,
    ecs_vec_t *out);

/** The control of a terrain tile with a biome read back from the GPU backend, for tests: its
 * cell of the control atlas of its grid mesh (gpu_terrain_resolve.c) */
typedef struct box_render_terrain_control_read_t {
    uint32_t slot;              /**< Slot of the tile */
    int32_t cells;              /**< Cells along an edge of the tile */
    int32_t cell;               /**< Intervals along an edge of a cell */
    int32_t width;              /**< Texels across the region read */
    int32_t height;             /**< Texels down the region read */
    uint8_t *texels;            /**< RGBA8 texels, rows first, freed by the caller */
} box_render_terrain_control_read_t;

/** Request a readback of the control of the terrain tile of a slot from the GPU backend of a
 * world, delivered once the tile was resolved and the copy mapped.
 *
 * @param world The world
 * @param slot The slot (TerrainTile.slot)
 * @return Whether the world renders with the GPU backend
 */
bool box_render_gpu_terrain_control_read(
    ecs_world_t *world,
    uint32_t slot);

/** Take the control readbacks the GPU backend of a world delivered since the last call.
 *
 * @param world The world
 * @param out Receives box_render_terrain_control_read_t
 * @return Whether the world renders with the GPU backend
 */
bool box_render_gpu_terrain_control_reads(
    ecs_world_t *world,
    ecs_vec_t *out);

/** Request a readback of the image of a texture graph of the GPU backend of a world, or of the
 * value of one of its nodes, which the graph then keeps materialized in a texture.
 *
 * The backend copies it after the next evaluation that has it, or at once from the image of a
 * graph that is evaluated, and delivers it once the copy mapped, unless
 * box_render_gpu_options_t.readback_delivery holds. The output node reads as the image.
 *
 * @param world The world
 * @param handle Texture handle of the graph
 * @param node Index of the node in the compiled graph, -1 for the image
 * @param ticket Number the delivered readback carries
 * @return Whether the world renders with the GPU backend
 */
bool box_render_gpu_texture_graph_read(
    ecs_world_t *world,
    uint32_t handle,
    int32_t node,
    uint32_t ticket);

/** Take the texture graph readbacks the GPU backend of a world delivered since the last call.
 *
 * @param world The world
 * @param out Receives box_render_texture_read_t, without texture and node entities
 * @return Whether the world renders with the GPU backend
 */
bool box_render_gpu_texture_graph_reads(
    ecs_world_t *world,
    ecs_vec_t *out);

/** Request a readback of the image of the TextureGraph of a texture entity, or of the value of
 * one of its nodes, see box_render_gpu_texture_graph_read.
 *
 * @param world The world
 * @param texture The texture entity
 * @param node The node entity, 0 for the image
 * @param ticket Number the delivered readback carries
 * @return Whether the request was made: the world renders with the GPU backend, the graph of
 * the texture was sent to it and the node is part of it
 */
bool box_render_texture_graph_read(
    ecs_world_t *world,
    ecs_entity_t texture,
    ecs_entity_t node,
    uint32_t ticket);

/** Take the texture graph readbacks delivered since the last call, with their texture and node
 * entities.
 *
 * @param world The world
 * @param out Receives box_render_texture_read_t
 * @return Whether the world renders with the GPU backend
 */
bool box_render_texture_graph_reads(
    ecs_world_t *world,
    ecs_vec_t *out);

/** Settings of the GPU backend, fixed when it is created */
typedef struct box_render_gpu_backend_desc_t {
    bool no_shader_cache;       /**< Add a unique suffix to shader and pipeline entry points to
                                 *   force a fresh compile across OS, browser and driver caches */
    bool clear_shader_cache;    /**< The shader cache of the OS is removed when the backend is
                                 *   created, before its device compiles a shader: the Metal
                                 *   shader cache of the process on macOS, a warning elsewhere */
} box_render_gpu_backend_desc_t;

/** Create the backend that renders with webgpu, available when built with BOX_RENDER_WGPU.
 *
 * The device is created by init on the thread that renders and released by fini.
 *
 * @param desc Settings of the backend
 * @return The backend, which frees its state with its free callback
 */
box_render_backend_t box_render_gpu_backend(
    const box_render_gpu_backend_desc_t *desc);

/** Get the GPU backend of a world.
 *
 * @param world The world
 * @return The backend state, NULL when the world renders with another backend
 */
struct box_gpu_t* box_render_gpu(
    const ecs_world_t *world);

/** Read the counters of the GPU backend of a world.
 *
 * @param world The world
 * @param stats The counters
 * @return Whether the world renders with the GPU backend
 */
bool box_render_gpu_stats(
    ecs_world_t *world,
    box_render_gpu_stats_t *stats);

/** The device of the GPU backend, set when it is created or released */
typedef struct box_render_gpu_device_t {
    bool ready;                 /**< The device exists */
    bool failed;                /**< Creating the device failed */
    bool timestamps;            /**< The device has timestamp queries, which GPU timing needs */
    bool clip_distances;        /**< The device has the clip distances feature, which clips the
                                 *   octants of the point light tiles */
    int32_t texture_layers;     /**< maxTextureArrayLayers of the device, 0 before it exists */
    bool texture_bc;            /**< The device has texture-compression-bc */
    bool texture_astc;          /**< The device has texture-compression-astc */
} box_render_gpu_device_t;

/** Choose the codec of the palettes from a request and the features of a device: the request,
 * the first the device has for BOX_RENDER_CODEC_AUTO, none when the device lacks it.
 *
 * @param request The codec requested
 * @param bc Whether the device has texture-compression-bc
 * @param astc Whether the device has texture-compression-astc
 * @return BOX_RENDER_CODEC_NONE, _BC or _ASTC
 */
box_render_texture_codec_t box_render_texture_codec_select(
    box_render_texture_codec_t request,
    bool bc,
    bool astc);

/** Read the device of the GPU backend of a world.
 *
 * @param world The world
 * @param device The device
 * @return Whether the world renders with the GPU backend
 */
bool box_render_gpu_device(
    ecs_world_t *world,
    box_render_gpu_device_t *device);

/** Pass labels a GPU timing tells apart at most; the passes of further labels count only in
 * the totals */
#define BOX_RENDER_GPU_TIMING_LABELS (96)

/** Timings the GPU backend keeps until box_render_gpu_timings takes them; it drops newer ones */
#define BOX_RENDER_GPU_TIMING_KEEP (1024)

/** GPU time of the passes of one packet, measured with timestamp queries.
 *
 * A pass counts the time from where the passes before it ended to where it ends, as the passes of
 * a tiled GPU overlap, so the times of the labels add up to busy_ms, the time the GPU worked.
 */
typedef struct box_render_gpu_timing_t {
    box_terrain_work_t terrain; /**< Terrain work associated with this sample */
    bool incomplete;            /**< Whether timing data is incomplete */
    int64_t frame;          /**< Frame the packet was extracted in, box_render_packet_t.frame */
    double begin_ms;            /**< Time spent starting the frame in milliseconds */
    double busy_ms;         /**< Milliseconds the GPU worked on the passes of the packet */
    double span_ms;         /**< Milliseconds from the start of the first pass to the end of the
                             *   last, busy_ms plus the time the GPU idled between them */
    int32_t passes;         /**< Passes timed */
    int32_t labels;         /**< Entries of label and label_ms */
    const char *label[BOX_RENDER_GPU_TIMING_LABELS]; /**< Labels of the passes, static strings */
    double label_ms[BOX_RENDER_GPU_TIMING_LABELS]; /**< Milliseconds the passes of each label
                             *   added to busy_ms */
} box_render_gpu_timing_t;

/** Take the GPU timings of the packets the GPU finished since the last call, oldest first.
 *
 * @param world The world
 * @param out Receives the timings
 * @param count Timings out has room for
 * @return The timings written to out; the rest stays for the next call
 */
int32_t box_render_gpu_timings(
    ecs_world_t *world,
    box_render_gpu_timing_t *out,
    int32_t count);

/** When the GPU backend applies the outcome of a shader compile or a pipeline creation.
 *
 * Natively a compile outcome arrives during the compile, in the browser after the frame; tests
 * pick a delayed delivery to run the asynchronous path of the browser natively. Pipelines are
 * delivered at the start of a packet, except while held.
 */
typedef enum box_render_compile_delivery_t {
    BOX_RENDER_COMPILE_AT_ONCE = 0,     /**< During the compile, the native default */
    BOX_RENDER_COMPILE_HOLD = 1,        /**< Held until the delivery changes */
    BOX_RENDER_COMPILE_NEXT_PACKET = 2, /**< At the start of the next packet, oldest first */
    BOX_RENDER_COMPILE_NEWEST_FIRST = 3 /**< At the start of the next packet, newest first */
} box_render_compile_delivery_t;

/** When the GPU backend publishes the cull counters it read back.
 *
 * Copies finish mapping in any order; tests hold them and publish them newest first to make
 * an older frame arrive after a newer one.
 */
typedef enum box_render_readback_delivery_t {
    BOX_RENDER_READBACK_AT_ONCE = 0,     /**< Every mapped copy, in slot order, the default */
    BOX_RENDER_READBACK_HOLD = 1,        /**< Mapped copies wait until the delivery changes */
    BOX_RENDER_READBACK_NEWEST_FIRST = 2, /**< Every mapped copy, newest frame first */
    BOX_RENDER_READBACK_ONE_NEWEST = 3   /**< Only the newest mapped copy per frame */
} box_render_readback_delivery_t;

/** Options of the GPU backend of a world, for tests and tools. The backend takes them at the
 * start of each packet. */
typedef struct box_render_gpu_options_t {
    bool stats_detail;          /**< The counters that cost GPU work are on: the read back of
                                 *   the cull counters also copies the draw arguments to count
                                 *   the triangles the indirect draws drew. Off by default */
    bool timing;                /**< Every pass of a packet writes timestamps, and each packet
                                 *   yields a box_render_gpu_timing_t once the GPU finished it.
                                 *   Needs box_render_gpu_device_t.timestamps. Off by default */
    bool shadow_core;           /**< The octants of the point light tiles render the core
                                 *   WebGPU way, discarding the fragments outside an octant,
                                 *   even when the device has clip distances */
    box_render_compile_delivery_t compile_delivery; /**< When shader compile and pipeline
                                 *   outcomes apply. After a return to BOX_RENDER_COMPILE_AT_ONCE
                                 *   held ones apply oldest first next packet, unused till then */
    box_render_readback_delivery_t readback_delivery; /**< When and in which order mapped
                                 *   copies of the cull counters are published */
    uint32_t cull_window;       /**< Max 4 byte words per cull page, bound whole as storage, at
                                 *   least 1, by default the 128 MiB all WebGPU devices bind;
                                 *   draw visible slots and view occlusion history use pages */
    int32_t cull_copies;        /**< Undrawn copies of the cascade 0 frustum each shadowed view
                                 *   culls (>= 0), read by box_gpu_cull_stats_read, so a test can
                                 *   cull more than BOX_GPU_CULL_GROUP_VIEWS, as cascades + i */
    box_render_texture_codec_t palette_codec; /**< Codec requested for the palette arrays,
                                 *   BOX_RENDER_CODEC_AUTO by default; one the device lacks falls
                                 *   back to none */
    float terrain_bake_ms;      /**< GPU budget in ms for page bakes without load waits, default
                                 *   1. Bake at least one page and all missing pinned pages */
} box_render_gpu_options_t;

/** Read the options of the GPU backend of a world.
 *
 * @param world The world
 * @param options The options
 * @return Whether the world renders with the GPU backend
 */
bool box_render_gpu_get_options(
    ecs_world_t *world,
    box_render_gpu_options_t *options);

/** Set the options of the GPU backend of a world, which apply from its next packet.
 *
 * @param world The world
 * @param options The options
 * @return Whether the world renders with the GPU backend and the options are valid
 */
bool box_render_gpu_set_options(
    ecs_world_t *world,
    const box_render_gpu_options_t *options);

/** Take the oldest shader compile result the GPU backend of a world has not handed out yet.
 *
 * @param world The world
 * @param result Receives the result, its message is released with ecs_os_free
 * @return Whether there was a result
 */
bool box_render_gpu_shader_result(
    ecs_world_t *world,
    box_render_shader_result_t *result);

/** Get the backend of a world.
 *
 * @param world The world
 * @return The backend, valid until the backend is replaced
 */
const box_render_backend_t* box_render_get_backend(
    const ecs_world_t *world);

/** Render with the GPU backend unless the world was given a backend of its own.
 *
 * The box.surface module calls this when a surface is set, so a world without surfaces never
 * creates a device. Without BOX_RENDER_WGPU the empty backend stays.
 *
 * @param world The world
 */
void box_render_use_gpu(
    ecs_world_t *world);

/** Copy bytes of a buffer of the GPU backend of a world into memory, waiting for the copy.
 *
 * Only call this when the main thread renders (RenderSettings.main_thread), after
 * box_render_sync, so the device is used by one thread; a call from another thread than the
 * one that renders asserts, and returns false when asserts are compiled out.
 *
 * @param world The world
 * @param handle Handle of the buffer
 * @param offset Byte offset in the buffer, a multiple of 4
 * @param size Bytes to copy, a multiple of 4
 * @param out Receives the bytes
 * @return Whether the backend is the GPU backend and the bytes were copied
 */
bool box_render_gpu_read_buffer(
    ecs_world_t *world,
    uint32_t handle,
    uint32_t offset,
    uint32_t size,
    void *out);

/** Read back what the cull pass of a view kept in the last target the GPU backend rendered.
 *
 * Only call this when the main thread renders (RenderSettings.main_thread), after
 * box_render_sync, so the device is used by one thread; a call from another thread than the
 * one that renders asserts, and returns false when asserts are compiled out.
 *
 * @param world The world
 * @param view Entity with the View
 * @param out Receives the counts
 * @return Whether the last rendered target culled for the view
 */
bool box_render_gpu_cull_stats(
    ecs_world_t *world,
    ecs_entity_t view,
    box_render_cull_stats_t *out);

/** Take the culling status of the views the GPU backend read back since the last call.
 *
 * @param world The world
 * @param out Receives box_render_cull_status_t, one per view, the latest counts
 * @return Whether the world renders with the GPU backend
 */
bool box_render_gpu_cull_status(
    ecs_world_t *world,
    ecs_vec_t *out);

/** What a view renders a frame with about the frame before it, the temporal members of View in
 * etc/shaders/include/view.wgsl */
typedef struct box_render_temporal_t {
    mat4 prev_view_proj;        /**< View projection of the previous frame the view rendered,
                                 *   the one of this frame when the history is not valid */
    vec4 prev_camera;           /**< World position of the camera in that frame, w 1 */
    uint32_t frame_index;       /**< Frames rendered since the last reset, 0 on a reset */
    bool valid;                 /**< The previous frame is the history of this one */
    int64_t prev_frame;         /**< Packet frame of the previous frame the view rendered, -1
                                 *   for none */
} box_render_temporal_t;

/** History of a view in a target, kept by a backend from frame to frame */
typedef struct box_render_history_t {
    uint32_t target;            /**< Handle of the target */
    ecs_entity_t view;          /**< View entity, 0 for a capture without a view */
    int64_t frame;              /**< Packet frame the view last rendered in */
    ecs_entity_t camera;        /**< Camera entity of that frame */
    int32_t width;              /**< Render width of that frame */
    int32_t height;             /**< Render height of that frame */
    mat4 proj;                  /**< Projection of that frame */
    mat4 view_proj;             /**< View projection of that frame */
    vec4 camera_position;       /**< Position of the camera in that frame relative to its render
                                 *   origin, w 1 */
    dvec3 origin;               /**< Render origin of that frame, which view_proj and
                                 *   camera_position are relative to */
    box_render_temporal_t current; /**< What the view rendered that frame with */
} box_render_history_t;

/** Advance the history of a view in a target to a frame and get what the frame renders with.
 *
 * The history restarts, invalid at frame index 0, on the first frame of the view in the target,
 * when the render size, camera entity or projection changed, or with history_reset. A second call
 * in a frame returns the same. A render origin move keeps it, moving the previous frame along.
 *
 * @param histories box_render_history_t of the backend
 * @param target Handle of the target
 * @param v The view
 * @param origin Render origin of the packet
 * @param frame Packet frame
 * @param width Render width
 * @param height Render height
 * @param proj Projection the view renders the target with
 * @return The temporal state of the frame, valid until the next call
 */
const box_render_temporal_t* box_render_history_update(
    ecs_vec_t *histories,
    uint32_t target,
    const box_render_view_t *v,
    const double *origin,
    int64_t frame,
    int32_t width,
    int32_t height,
    const mat4 proj);

/** Find the history of a view in a target.
 *
 * @param histories box_render_history_t of the backend
 * @param target Handle of the target, 0 for the first target of the view
 * @param view View entity
 * @return The history, NULL for none
 */
const box_render_history_t* box_render_history_find(
    const ecs_vec_t *histories,
    uint32_t target,
    ecs_entity_t view);

/** Drop the histories of the views that did not render in a frame.
 *
 * @param histories box_render_history_t of the backend
 * @param frame Packet frame that rendered
 */
void box_render_history_sweep(
    ecs_vec_t *histories,
    int64_t frame);

#endif
