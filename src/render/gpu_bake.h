/**
 * @file render/gpu_bake.h
 * @brief State of the probe and reflection captures shared by gpu_bake.c and gpu_bake_time.c,
 * which measures them.
 */

#ifndef BOX_RENDER_GPU_BAKE_H
#define BOX_RENDER_GPU_BAKE_H

#include "gpu_environment.h"
#include "shadows.h"
#include "packet_probe.h"

/** Axis of a ZH3 probe: the normalized luminance (0.2126, 0.7152, 0.0722) of its band 1
 * coefficients E1..E3 in Sloan's order (y, z, x), +z when its length is below
 * BOX_RENDER_ZH3_AXIS_EPSILON, as zh3_axis() of etc/shaders/include/sh.wgsl.
 *
 * @param band1 E1, E2 and E3, linear rgb: 3 rows
 * @param out Receives the axis
 */
void box_render_zh3_axis(
    const float band1[][4],
    float out[3]);

/** Pack L2 SH irradiance into ZH3: bands 0 and 1 as they are, and per channel the projection
 * z = sum_m E_2m y_m of band 2 onto y_m = sqrt(4 pi / 5) Y_2m(axis).
 *
 * @param sh The L2 coefficients, linear rgb, w unused
 * @param out Receives the ZH3 probe
 */
void box_render_sh_to_zh3(
    const float sh[BOX_RENDER_SH_COEFFICIENTS][4],
    float out[BOX_RENDER_ZH3_VECTORS][4]);

#ifdef BOX_RENDER_WGPU

/** Uniforms of a probe volume, as Volume of etc/shaders/include/probes.wgsl, followed by the
 * frame of a sector grid as SectorVolume reads it */
typedef struct box_gpu_volume_uniforms_t {
    float origin[4];                /**< First probe, w is the spacing */
    uint32_t size[4];               /**< Probes per axis, w is 1 when views sample the probes, 2
                                     *   for a sector grid in the frame of its rows */
    float rows[3][4];               /**< World to grid frame rows of a sector grid */
    float sector[4];                /**< Its sector in the shading block, portals, blend */
    float portals[BOX_RENDER_SECTOR_PORTALS * BOX_RENDER_SECTOR_PORTAL][4]; /**< Its portals */
} box_gpu_volume_uniforms_t;

/** A bind group of a probe volume with a sector grid that views sample with it */
typedef struct box_gpu_volume_pair_t {
    const struct box_gpu_volume_t *scene; /**< Volume of the scene, or the 1x1x1 volume */
    uint32_t scene_buffer;          /**< Its probe buffer */
    const struct box_gpu_volume_t *sector; /**< The sector grid */
    uint32_t sector_buffer;         /**< Its probe buffer */
    WGPUBindGroup group;            /**< The group, as group 3 */
} box_gpu_volume_pair_t;

/** An irradiance probe volume: grid uniforms, two buffers with the SH of every probe, which
 * the passes of a bake read and write in turn, the validity mask and the visibility maps */
typedef struct box_gpu_volume_t {
    WGPUBuffer grid;                /**< box_gpu_volume_uniforms_t */
    WGPUBuffer probes[2];           /**< BOX_RENDER_ZH3_VECTORS vec4 per probe */
    WGPUBuffer valid;               /**< A byte per cell, a bit per corner probe views sample */
    WGPUBuffer visibility;          /**< BOX_GPU_VISIBILITY_TEXELS packed halves per probe */
    uint32_t count;                 /**< Probes of the volume */
    float spacing;                  /**< World units between neighbouring probes */
    double origin[3];               /**< World position of the first probe, relative to the
                                     *   origin of the world */
    uint32_t size[3];               /**< Probes per axis */
    bool turned;                    /**< A sector grid in the frame of its rows, its origin in
                                     *   that frame */
    box_gpu_volume_uniforms_t frame; /**< rows, sector and portals of a sector grid */
    WGPUBindGroup group[2];         /**< Binds the grid, a probe buffer, the mask and the
                                     *   visibility as group 3 */
} box_gpu_volume_t;

/** The irradiance probe volumes */
typedef struct box_gpu_probe_volumes_t {
    WGPUBindGroupLayout layout;     /**< Binds the probe volume and the sector grid a view
                                     *   samples */
    ecs_map_t map;                  /**< Handle to box_gpu_volume_t */
    ecs_vec_t pairs;                /**< box_gpu_volume_pair_t, groups of a volume with a sector
                                     *   grid, released when a volume is */
    box_gpu_volume_t *none;         /**< 1x1x1 volume of the views that use the hemisphere */
} box_gpu_probe_volumes_t;

/** The compute pipelines of the reflection cubes, in the set of box_gpu_reflections_t */
typedef enum box_gpu_reflect_pipeline_t {
    BOX_GPU_REFLECT_STORE,          /**< Stores the faces of an atlas into mip 0 of the cubes */
    BOX_GPU_REFLECT_MIP,            /**< Box filters a mip level into the next */
    BOX_GPU_REFLECT_PREFILTER,      /**< GGX prefilters the source cubes into a mip level */
    BOX_GPU_REFLECT_PIPELINES       /**< Pipelines of the set */
} box_gpu_reflect_pipeline_t;

/** The reflection probe cubemaps and the passes that store, mip and prefilter them */
typedef struct box_gpu_reflections_t {
    ecs_map_t map;                  /**< Handle to box_gpu_reflect_t */
    WGPUBindGroupLayout store_layout; /**< Binds a face atlas and mip 0 of a cube array */
    WGPUPipelineLayout store_pipeline_layout; /**< Pipeline layout of the store */
    WGPUBindGroupLayout mip_layout; /**< Binds two mip levels of a cube array */
    WGPUPipelineLayout mip_pipeline_layout; /**< Pipeline layout of the mip pass */
    WGPUBindGroupLayout prefilter_layout; /**< Binds the source cubes and a mip level */
    WGPUPipelineLayout prefilter_pipeline_layout; /**< Pipeline layout of the prefilter */
    box_gpu_compute_set_t pipelines; /**< Pipeline of each box_gpu_reflect_pipeline_t, of the
                                     *   bake shader */
    WGPUSampler sampler;            /**< Trilinear sampler of the source cubes */
    box_gpu_reflect_t *source;      /**< Source cubes of a chunk, NULL before the first */
    box_gpu_reflect_t *none;        /**< One black slot, bound by views without probes */
} box_gpu_reflections_t;

/** Probes captured by one command buffer at most */
#define BOX_GPU_BAKE_CHUNK (128)

/** Timestamp measurements in flight at most, three per packet */
#define BOX_GPU_BAKE_READBACKS (12)

/** Milliseconds a measurement of the captures of one packet may take at most, longer ones are
 * stale timestamps or a stalled queue and are dropped */
#define BOX_GPU_BAKE_MEASURE_MAX (1000.0)

/** Timestamp queries of a readback: the beginning of the span, a scratch end of the pass that
 * begins it, a scratch beginning of the pass that ends it and the end of the span.
 *
 * Every timed pass writes both of its timestamps: the browser passes an undefined index on as
 * 4294967295, out of range of the query set, which makes the command buffer invalid */
#define BOX_GPU_BAKE_QUERIES (4)

/** Byte alignment of the destination of a query resolve */
#define BOX_GPU_BAKE_RESOLVE_ALIGN (256)

/** Kind of captures, each with its own atlas, render bundles, timing and results */
typedef enum box_gpu_bake_kind_t {
    BOX_GPU_BAKE_PROBES,            /**< Probe captures of the bake batches */
    BOX_GPU_BAKE_REFLECT,           /**< Reflection captures */
    BOX_GPU_BAKE_ENVIRONMENT,       /**< Processing of the environments, timed only */
    BOX_GPU_BAKE_KINDS              /**< Kinds of captures */
} box_gpu_bake_kind_t;

/** A copy of the two timestamps around the captures of a packet */
typedef struct box_gpu_bake_readback_t {
    box_gpu_readback_t copy;        /**< Mappable copy of the resolved timestamps */
    bool finished;                  /**< The queue finished the commands of the timestamps */
    int32_t probes;                 /**< Probes the measured captures held, or environments
                                     *   processed */
    int32_t kind;                   /**< box_gpu_bake_kind_t of the captures */
} box_gpu_bake_readback_t;

/** A measurement of the captures of a packet from the CPU, used without timestamp queries:
 * from the start of their recording until the queue reports their work done */
typedef struct box_gpu_bake_done_t {
    struct box_gpu_bake_t *bake;    /**< The capture state */
    box_gpu_t *gpu;                 /**< The backend */
    uint64_t start;                 /**< ecs_os_now when the captures started recording */
    int32_t probes;                 /**< Probes the captures held, 0 while the slot is free */
    int32_t kind;                   /**< box_gpu_bake_kind_t of the captures */
} box_gpu_bake_done_t;

/** The timestamps around the captures of a packet */
typedef struct box_gpu_bake_timer_t {
    int32_t readback;               /**< Readback of the timestamps, -1 when not measured */
    bool begun;                     /**< The first cull pass wrote the starting timestamp */
    bool ended;                     /**< The last projection wrote the ending timestamp */
} box_gpu_bake_timer_t;

/** Uniforms of the SH projection, as in Params of etc/shaders/bake_sh.wgsl */
typedef struct box_gpu_bake_params_t {
    uint32_t size[4];               /**< Face edge in texels, probes of the chunk, 1 when the
                                     *   texels nothing covered see the environment, 1 when
                                     *   the projection writes the ZH3 of a volume */
    float sky[4];                   /**< Linear ambient light from above */
    float ground[4];                /**< Linear ambient light from below */
    uint32_t probes[BOX_GPU_BAKE_CHUNK]; /**< Volume index or cubemap slot of each probe */
    uint32_t lights[4];             /**< Baked lights, the directional ones among them first */
    float near_[4];                 /**< Near plane of the faces, pixels per unit at depth 1,
                                     *   smallest size in pixels, spacing of the probes */
    float positions[BOX_GPU_BAKE_CHUNK][4]; /**< World position of each probe of the chunk */
    float environment[BOX_RENDER_SH_COEFFICIENTS][4]; /**< SH irradiance of the environment,
                                     *   copied from its buffer on the GPU when size[2] is 1 */
    float axes[BOX_GPU_BAKE_CHUNK * 3][4]; /**< World x, y and z axes of each probe of the
                                     *   chunk when lights[2] is 1, which turns its faces */
} box_gpu_bake_params_t;

/** Uniforms of the cull of one batch of a chunk, as CullJob of etc/shaders/bake_sh.wgsl */
typedef struct box_gpu_bake_job_t {
    uint32_t first;                 /**< First slot, or first entry of the lists when listed */
    uint32_t count;                 /**< Instances of the batch */
    uint32_t list;                  /**< 1 when first indexes the lists, 0 for a range */
    uint32_t draw;                  /**< Index of the batch among the batches of the chunk */
    float center[3];                /**< Center of the mesh bounds */
    uint32_t index_count;           /**< Indices of the mesh */
    float extent[3];                /**< Half size of the mesh bounds */
    uint32_t region;                /**< First entry of the batch in the slots of a face */
    uint32_t draws;                 /**< Batches of the chunk */
    uint32_t stride;                /**< Slots of a face, those of every batch */
    uint32_t blocks;                /**< Block of the first instances of the batch */
    uint32_t asset_base;            /**< box_gpu_mesh_t.asset_base of the mesh of the batch */
} box_gpu_bake_job_t;

/** The batches of an instance page the cull of a chunk tests in one dispatch */
typedef struct box_gpu_bake_run_t {
    WGPUBindGroup page;             /**< Instance page the cull reads */
    uint32_t first;                 /**< Job of the first batch */
    uint32_t count;                 /**< Batches of the page */
    uint32_t first_block;           /**< Block of the first batch */
    uint32_t blocks;                /**< Blocks of the batches of the page */
} box_gpu_bake_run_t;

/** Instances of a batch whose bounds the cull tests together, as CullBlock of bake_sh.wgsl */
typedef struct box_gpu_bake_block_t {
    uint32_t job;                   /**< Job of the batch */
    uint32_t start;                 /**< First instance of the block in the batch */
    uint32_t count;                 /**< Instances of the block */
    uint32_t pad;                   /**< Pads the block to the size of CullBlock */
} box_gpu_bake_block_t;

/** Uniforms of the cull of one instance page of a chunk, as CullRun of bake_sh.wgsl */
typedef struct box_gpu_bake_run_uniforms_t {
    uint32_t first;                 /**< Job of the first batch */
    uint32_t first_block;           /**< Block of the first batch */
    uint32_t pad[2];                /**< Pads the run to the size of CullRun */
    int32_t origin[4];              /**< The render origin, as box_gpu_origin_split packs it */
} box_gpu_bake_run_uniforms_t;

/** A batch the faces of the captures draw, with what its draws bind */
typedef struct box_gpu_bake_draw_t {
    int32_t batch;                  /**< Index of the batch in the packet */
    uint32_t region;                /**< First entry of the batch in the slots of a face */
    uint32_t count;                 /**< Instances of the batch */
    WGPURenderPipeline pipeline;    /**< Forward pipeline, NULL when it draws nothing */
    WGPUBindGroup material;         /**< Texture layers and sampler */
    uint32_t kind;                  /**< Dynamic offset of the DrawKind in material */
    WGPUBindGroup instances;        /**< Instance page with the surface assets of the mesh */
    WGPUBindGroup page;             /**< Instance page the cull reads, not held by the bundles */
    WGPUBuffer buffer;              /**< Buffer with the vertices and indices of the mesh */
    uint64_t mesh;                  /**< Id of the mesh (box_gpu_mesh_t.id) */
    uint64_t vertex_offset;         /**< Offset of the vertices in buffer */
    uint64_t vertex_size;           /**< Bytes of the vertices */
    uint64_t data_offset;           /**< Offset of the per vertex data in buffer */
    uint64_t data_size;             /**< Bytes of the per vertex data, 0 for none */
    uint64_t index_offset;          /**< Offset of the indices in buffer */
    uint64_t index_size;            /**< Bytes of the indices */
} box_gpu_bake_draw_t;

/** What the render bundles of the faces bind besides their batches */
typedef struct box_gpu_bake_key_t {
    WGPUBuffer lights;              /**< Light buffer of the faces */
    uint64_t lights_size;           /**< Bytes of the light buffer */
    WGPUBuffer clusters;            /**< Cluster buffer of the faces */
    WGPUTextureView shadow;         /**< Shadow map of the faces */
    WGPUBindGroup ambient;          /**< Volume group of the ambient term */
    WGPUBuffer slots;               /**< Visible slots */
    WGPUBuffer args;                /**< Indirect draw arguments */
    uint32_t stride;                /**< Slots of a face */
    uint32_t pad;                   /**< Keeps the key free of padding */
} box_gpu_bake_key_t;

/** The atlas the faces of one kind of captures render into and the render bundles of its faces */
typedef struct box_gpu_bake_set_t {
    WGPURenderBundle *bundles;      /**< Draws of each face of a chunk, NULL before they exist */
    int32_t bundle_count;           /**< Faces the bundles cover */
    WGPUBindGroup faces_group;      /**< View group the bundles bind, NULL with no bundles */
    box_gpu_bake_key_t key;         /**< What the bundles bind, held while they exist */
    ecs_vec_t key_draws;            /**< box_gpu_bake_draw_t the bundles draw, held as well */
    int32_t size;                   /**< Face edge of the atlas tiles, 0 before they exist */
    int32_t probes;                 /**< Rows of the atlas, one per probe of a chunk */
    WGPUTexture color;              /**< rgba16float atlas of the faces */
    WGPUTextureView color_view;     /**< View the faces render into and the projection reads */
    WGPUTexture depth;              /**< Depth32float atlas of the faces */
    WGPUTextureView depth_view;     /**< View the faces render into */
    WGPUTextureView depth_read;     /**< Depth aspect view the projection reads */
    box_gpu_group_t project_group;  /**< Binds the atlas and the probes of the projection */
} box_gpu_bake_set_t;

/** The captures of one bake or reflection batch: what their faces render and where they go */
typedef struct box_gpu_bake_pass_t {
    int32_t kind;                   /**< box_gpu_bake_kind_t */
    const box_render_bake_batch_t *bake; /**< The bake batch, NULL for reflections */
    const box_render_reflect_batch_t *reflect; /**< The reflection batch, NULL for a bake */
    ecs_entity_t scene;             /**< Scene of the batches the faces draw */
    int32_t size;                   /**< Face edge in texels */
    box_render_view_t rv;           /**< View with the lights the faces are shaded with */
    float sky[4];                   /**< Linear ambient light from above of the sky radiance */
    float ground[4];                /**< Linear ambient light from below of the sky radiance */
    const box_gpu_environment_t *environment; /**< Processed environment of the sky radiance
                                     *   in place of the hemisphere, NULL for none */
    WGPUBindGroup ambient;          /**< Volume group the faces shade their ambient term with */
    box_gpu_volume_t *volume;       /**< Volume a bake writes, NULL for reflections */
    const box_gpu_reflect_t *cube;  /**< Cubemap array reflections write, NULL for a bake */
    float spacing;                  /**< Spacing of the probes of the volume */
    bool sun;                       /**< The faces are shadowed by the capture cascade */
    box_render_cascade_t cascade;   /**< The capture cascade, fitted to the bounds */
    const box_render_probe_capture_t *probes; /**< The probes of the batch */
    int32_t count;                  /**< Probes of the batch */
    bool carried;                   /**< The faces draw the batches a mover carries, not the
                                     *   static ones, and the ambient group is a sector grid
                                     *   that covers every fragment (View.reflection.z) */
    int32_t sector;                 /**< Index of the sector whose carried batches the faces
                                     *   draw (box_render_bake_batch_t.sector_index), -1 for
                                     *   every carried batch */
    box_render_place_t place;       /**< The sectors the faces show */
} box_gpu_bake_pass_t;

/** The compute pipelines of the bake shader the captures use, in the set of box_gpu_bake_t */
typedef enum box_gpu_bake_pipeline_t {
    BOX_GPU_BAKE_PROJECT,           /**< Projection */
    BOX_GPU_BAKE_CULL,              /**< Cull */
    BOX_GPU_BAKE_BOUNDS,            /**< Block bounds */
    BOX_GPU_BAKE_PIPELINES          /**< Pipelines of the set */
} box_gpu_bake_pipeline_t;

struct box_gpu_bake_t {
    WGPUBindGroupLayout layout;     /**< Bind group layout of the projection */
    WGPUPipelineLayout pipeline_layout; /**< Pipeline layout of the projection */
    WGPUBindGroupLayout cull_layout; /**< Bind group layout of the cull */
    WGPUPipelineLayout cull_pipeline_layout; /**< Pipeline layout of the cull */
    WGPUBindGroupLayout bounds_layout; /**< Bind group layout of the block bounds */
    WGPUPipelineLayout bounds_pipeline_layout; /**< Pipeline layout of the block bounds */
    box_gpu_compute_set_t pipelines; /**< Pipeline of each box_gpu_bake_pipeline_t */
    WGPUBuffer jobs;                /**< box_gpu_bake_job_t of the batches, page by page */
    uint64_t jobs_size;             /**< Bytes of jobs */
    WGPUBuffer runs;                /**< box_gpu_bake_run_uniforms_t of the pages, a stride apart */
    uint64_t runs_size;             /**< Bytes of runs */
    WGPUBuffer blocks;              /**< box_gpu_bake_block_t of the batches, in job order */
    uint64_t blocks_size;           /**< Bytes of blocks */
    WGPUBuffer block_bounds;        /**< Bounds of each block, which the first chunk takes */
    uint64_t block_bounds_size;     /**< Bytes of block_bounds */
    WGPUBuffer slots;               /**< Visible entries (box_gpu_visible_t) of every face, batch
                                     *   by batch */
    uint64_t slots_size;            /**< Bytes of slots */
    WGPUBuffer args;                /**< Indirect draw arguments of every face and batch */
    uint64_t args_size;             /**< Bytes of args */
    WGPUBuffer lists;               /**< Slots of the listed batches */
    uint64_t lists_size;            /**< Bytes of lists */
    box_gpu_group_t cull_group;     /**< Binds the buffers of the cull */
    box_gpu_group_t bounds_group;   /**< Binds the buffers of the block bounds */
    bool bounds_stale;              /**< The next chunk takes the bounds of the blocks */
    uint32_t bounds_volume;         /**< Volume whose bake the bounds were taken for, 0 for none */
    uint32_t bounds_generation;     /**< Generation of that bake */
    ecs_vec_t bounds_jobs;          /**< box_gpu_bake_job_t the bounds were taken for */
    ecs_vec_t bounds_lists;         /**< uint32_t, the listed slots the bounds were taken for */
    WGPUTextureView kept_shadow;    /**< Capture shadow map kept for a bake, NULL for none */
    uint32_t kept_volume;           /**< Volume of the bake the shadow map was rendered for */
    uint32_t kept_generation;       /**< Generation of that bake */
    mat4 kept_matrix;               /**< Matrix of the cascade of the shadow map */
    ecs_vec_t draws;                /**< box_gpu_bake_draw_t of the bake batch */
    ecs_vec_t job_data;             /**< box_gpu_bake_job_t of the bake batch */
    ecs_vec_t run_data;             /**< Bytes of the uniforms of the runs of the bake batch */
    ecs_vec_t cull_runs;            /**< box_gpu_bake_run_t of the bake batch */
    ecs_vec_t block_data;           /**< box_gpu_bake_block_t of the bake batch */
    ecs_vec_t list_data;            /**< uint32_t, the slots of its listed batches */
    uint32_t stride;                /**< Slots of a face, those of every batch */
    int32_t chunk;
    box_gpu_bake_set_t sets[BOX_GPU_BAKE_KINDS]; /**< Atlas and bundles of each kind */
    WGPUBuffer uniforms;            /**< View uniforms of the faces of a chunk */
    WGPUBuffer params;              /**< box_gpu_bake_params_t of a chunk */
    WGPUBuffer clusters;            /**< One cluster that lists every point and spot light */
    ecs_vec_t view_data;            /**< Bytes of the view uniforms of a chunk */
    ecs_vec_t light_data;           /**< Words of the cluster buffer of a chunk */
    WGPUQuerySet queries;           /**< BOX_GPU_BAKE_QUERIES timestamps per readback, NULL
                                     *   without the feature */
    WGPUBuffer resolve;             /**< Resolved timestamps */
    box_gpu_bake_readback_t readbacks[BOX_GPU_BAKE_READBACKS]; /**< Timestamp copies */
    box_gpu_bake_done_t done[BOX_GPU_BAKE_READBACKS]; /**< Measurements without timestamps */
    box_render_bake_timing_t timing[BOX_GPU_BAKE_KINDS]; /**< Measured time of each kind not
                                                          *   yet taken, under the gpu lock */
    ecs_vec_t captured[BOX_GPU_BAKE_KINDS]; /**< box_render_bake_result_t of each kind not taken,
                                             *   under the gpu lock */
    int32_t in_flight;              /**< Chunks of the packet submitted since the queue was last
                                     *   waited for: a frame of few chunks does not wait */
};

/** Create the timestamp queries and their readbacks when the device has the feature.
 *
 * @param gpu The backend
 * @param b The capture state
 */
void box_gpu_bake_queries_init(
    box_gpu_t *gpu,
    box_gpu_bake_t *b);

/** Release the timestamp queries and their readbacks.
 *
 * @param b The capture state
 */
void box_gpu_bake_queries_fini(
    box_gpu_bake_t *b);

/** Map the timestamp copies that were submitted and publish the ones that arrived.
 *
 * @param gpu The backend
 * @param b The capture state
 */
void box_gpu_bake_readback_poll(
    box_gpu_t *gpu,
    box_gpu_bake_t *b);

/** Describe the timestamps of a pass that begins or ends the span a readback measures. Both
 * indices are in range; the end of the pass that begins the span and the beginning of the pass
 * that ends it go to scratch queries the readback ignores.
 *
 * @param b The capture state
 * @param readback Index of the readback
 * @param first Whether the pass begins the span
 * @param last Whether the pass ends the span
 * @param out Receives the timestamps
 * @return out
 */
const WGPUPassTimestampWrites* box_gpu_bake_writes(
    const box_gpu_bake_t *b,
    int32_t readback,
    bool first,
    bool last,
    WGPUPassTimestampWrites *out);

/** Find a free timestamp readback.
 *
 * @param b The capture state
 * @return Index of the readback, -1 without timestamps or when every one is in flight
 */
int32_t box_gpu_bake_readback(
    box_gpu_bake_t *b);

/** Mark the timestamps of a readback as submitted and ask when the queue finishes them.
 *
 * @param gpu The backend
 * @param r The readback
 */
void box_gpu_bake_readback_written(
    box_gpu_t *gpu,
    box_gpu_bake_readback_t *r);

/** Resolve the timestamps of the readbacks whose captures the queue finished and copy them into
 * their readbacks.
 *
 * @param gpu The backend
 * @param b The capture state
 */
void box_gpu_bake_resolve(
    box_gpu_t *gpu,
    box_gpu_bake_t *b);

/** Measure captures from the CPU until the queue reports their work done, the fallback of
 * devices without timestamp queries.
 *
 * @param gpu The backend
 * @param b The capture state
 * @param kind box_gpu_bake_kind_t of the captures
 * @param start ecs_os_now when the captures started recording
 * @param probes Probes the captures held
 */
void box_gpu_bake_done_measure(
    box_gpu_t *gpu,
    box_gpu_bake_t *b,
    int32_t kind,
    uint64_t start,
    int32_t probes);

/** Get the capture state, created on first use.
 *
 * @param gpu The backend
 * @return The state
 */
box_gpu_bake_t* box_gpu_bake_state(
    box_gpu_t *gpu);

/** Create the pipelines of the bake shader, the reflection ones among them, again when the
 * shader was recompiled.
 *
 * @param gpu The backend
 * @param b The capture state
 * @return Whether the shader has a module and the pipelines exist
 */
bool box_gpu_bake_ready(
    box_gpu_t *gpu,
    box_gpu_bake_t *b);

/** Create the probe volume state of the backend: the layout of the probe volumes and the
 * volume of views without one.
 *
 * @param gpu The backend
 */
void box_gpu_volume_init(
    box_gpu_t *gpu);

/** Release the probe volumes, their layout and the probe volume state.
 *
 * @param gpu The backend
 */
void box_gpu_volume_fini(
    box_gpu_t *gpu);

/** Write the grids of every probe volume relative to the render origin of the backend, after
 * it moved.
 *
 * @param gpu The backend
 */
void box_gpu_volumes_origin(
    box_gpu_t *gpu);

/** Create, refill or release a probe volume from a BOX_RENDER_VOLUME resource.
 *
 * @param gpu The backend
 * @param op What happens to the volume
 * @param handle Handle of the volume
 * @param desc Grid, SH and validity mask, NULL for a release
 * @param size Bytes of the description with its mask
 */
void box_gpu_volume_apply(
    box_gpu_t *gpu,
    box_render_resource_op_t op,
    uint32_t handle,
    const box_render_volume_desc_t *desc,
    uint32_t size);

/** Get the bind group of the probe volume a view samples.
 *
 * @param gpu The backend
 * @param v The view
 * @return The group of its volume, or of the 1x1x1 volume that leaves the hemisphere ambient
 */
WGPUBindGroup box_gpu_volume_group(
    box_gpu_t *gpu,
    const box_render_view_t *v);

/** Create the reflection state of the backend with the layouts of the reflection cubemap
 * passes.
 *
 * @param gpu The backend
 */
void box_gpu_reflect_init(
    box_gpu_t *gpu);

/** Release the reflection cubemaps, their pipelines, layouts and the reflection state.
 *
 * @param gpu The backend
 */
void box_gpu_reflect_fini(
    box_gpu_t *gpu);

/** Create or release the cubemap array of a scene from a BOX_RENDER_REFLECTION resource.
 *
 * A create of an existing handle at the same resolution copies every mip level of the slots
 * both arrays have into the new one.
 *
 * @param gpu The backend
 * @param op What happens to the array
 * @param handle Handle of the array
 * @param desc Resolution and slots, NULL for a release
 */
void box_gpu_reflect_apply(
    box_gpu_t *gpu,
    box_render_resource_op_t op,
    uint32_t handle,
    const box_render_reflection_desc_t *desc);

/** Get the cubemap array a view samples its reflection probes from.
 *
 * @param gpu The backend
 * @param v The view
 * @return The cubemap array of the scene of the view, NULL when the view samples no reflection
 *         probes or the backend lacks their buffer or array
 */
const box_gpu_reflect_t* box_gpu_reflect_of(
    box_gpu_t *gpu,
    const box_render_view_t *v);

/** Create a cube array and its views: the slots of a scene with mips down to
 * BOX_GPU_REFLECT_MIN_MIP texels and their SH, or source cubes with a full mip chain.
 *
 * @param gpu The backend
 * @param resolution Face edge of mip 0 in texels
 * @param cubes Cubemap slots
 * @param source Whether the cubes are source cubes
 * @return The cube array
 */
box_gpu_reflect_t* box_gpu_reflect_new(
    box_gpu_t *gpu,
    uint32_t resolution,
    uint32_t cubes,
    bool source);

/** Release a cube array and its views.
 *
 * @param c The cube array
 */
void box_gpu_reflect_free(
    box_gpu_reflect_t *c);

/** Create the texture, views and buffers of a cube array in place.
 *
 * @param gpu The backend
 * @param c The cube array, zeroed
 * @param desc What to create
 */
void box_gpu_reflect_create(
    box_gpu_t *gpu,
    box_gpu_reflect_t *c,
    const box_gpu_reflect_desc_t *desc);

/** Release the texture, views and buffers of a cube array without freeing it.
 *
 * @param c The cube array
 */
void box_gpu_reflect_release(
    box_gpu_reflect_t *c);

/** Check whether the store, mip and prefilter pipelines exist.
 *
 * @param gpu The backend
 * @return Whether the bake shader made them
 */
bool box_gpu_reflect_ready(
    box_gpu_t *gpu);

/** Record into a compute pass the reflect_mip dispatches that box filter each mip level of a
 * cube array from the level above, level 1 to the last.
 *
 * @param gpu The backend
 * @param pass The compute pass
 * @param params Uniforms, Params of bake_sh.wgsl whose size.y is the cubes the faces cover
 * @param params_size Bytes of the uniforms
 * @param levels 2D array view of each mip level
 * @param resolution Face edge of mip 0 in texels
 * @param mips Mip levels
 * @param faces Layers the dispatches cover, six per cube
 */
void box_gpu_reflect_mip_chain(
    box_gpu_t *gpu,
    WGPUComputePassEncoder pass,
    WGPUBuffer params,
    uint64_t params_size,
    const WGPUTextureView *levels,
    uint32_t resolution,
    uint32_t mips,
    uint32_t faces);

/** Record into a compute pass the reflect_prefilter dispatches that fill mip levels 1 to the
 * last of a cube array with the GGX prefiltered radiance of box filtered source cubes.
 *
 * @param gpu The backend
 * @param pass The compute pass
 * @param params Uniforms, Params of bake_sh.wgsl with the resolution as size.x, the cubes as
 *               size.y and the layer of each cube in probes
 * @param params_size Bytes of the uniforms
 * @param source Cube array view of the source cubes with their full mip chain
 * @param levels 2D array view of each mip level written
 * @param resolution Face edge of mip 0 in texels
 * @param mips Mip levels, the last one at least BOX_GPU_REFLECT_MIN_MIP texels
 * @param faces Layers the dispatches cover, six per cube
 */
void box_gpu_reflect_prefilter_chain(
    box_gpu_t *gpu,
    WGPUComputePassEncoder pass,
    WGPUBuffer params,
    uint64_t params_size,
    WGPUTextureView source,
    const WGPUTextureView *levels,
    uint32_t resolution,
    uint32_t mips,
    uint32_t faces);

/** Record the pass that writes the faces of a chunk of reflection captures into mip 0 of their
 * slots and fills every higher mip level of those slots with the GGX prefiltered radiance.
 *
 * The faces go to source cubes of the chunk as well, whose box filtered mips the prefilter
 * samples by the solid angle of each sample. The SH of the slots is the projection's.
 *
 * @param gpu The backend
 * @param encoder The encoder of the chunk
 * @param cube The cubemap array
 * @param params Uniforms of the chunk, Params of bake_sh.wgsl with the slots as its probes
 * @param params_size Bytes of the uniforms
 * @param atlas View of the face atlas of the chunk
 * @param environment Cube view of the environment texels nothing covered see when
 *        params.size.z is set, NULL for the black cube
 * @param count Probes of the chunk
 * @param writes Timestamps the pass writes, NULL for none
 * @return Whether the pass was recorded, false while the pipelines do not exist
 */
bool box_gpu_reflect_store(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_gpu_reflect_t *cube,
    WGPUBuffer params,
    uint64_t params_size,
    WGPUTextureView atlas,
    WGPUTextureView environment,
    int32_t count,
    const WGPUPassTimestampWrites *writes);

/** Release the state of the probe captures.
 *
 * @param gpu The backend
 */
void box_gpu_bake_fini(
    box_gpu_t *gpu);

/** Render the probe captures of a packet and project them onto the SH of their volumes, then
 * render its reflection captures into their cubemaps.
 *
 * @param gpu The backend
 * @param packet The packet, after its resources, uploads and scatters applied
 */
void box_gpu_bake_capture(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Get the bind group of a probe volume with a sector grid sampled with it, kept until a volume
 * is created or freed.
 *
 * @param gpu The backend
 * @param scene The volume, NULL for the 1x1x1 volume that leaves the hemisphere ambient
 * @param scene_buffer Its probe buffer
 * @param sector The sector grid
 * @param sector_buffer Its probe buffer
 * @return The group
 */
WGPUBindGroup box_gpu_volume_pair(
    box_gpu_t *gpu,
    const box_gpu_volume_t *scene,
    uint32_t scene_buffer,
    const box_gpu_volume_t *sector,
    uint32_t sector_buffer);

#endif

#endif
