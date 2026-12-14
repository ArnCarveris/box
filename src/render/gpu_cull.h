/**
 * @file render/gpu_cull.h
 * @brief GPU culling and hierarchical depth of the webgpu backend.
 *
 * The cull pass tests the instances of a view and its shadow cascades against
 * their frusta, size and depth pyramid (gpu_hiz.c) and compacts the visible ones into indirect
 * draws.
 */

#ifndef BOX_RENDER_GPU_CULL_H
#define BOX_RENDER_GPU_CULL_H

#include "gpu.h"
#include "packet_light.h"

#ifdef BOX_RENDER_WGPU

/** Levels of a depth pyramid at most, enough for a 16384 pixel axis */
#define BOX_GPU_HIZ_LEVELS (15)

/** Levels of a depth pyramid one dispatch of the pyramid shader writes */
#define BOX_GPU_HIZ_STEP (4)

/** Depth pyramid of a render size: power of two levels, each texel the farthest depth below it.
 *
 * The views of every target of that render size share it; a view builds it from its own depth
 * right before its late cull phase reads it.
 */
typedef struct box_gpu_hiz_t {
    uint32_t width;                 /**< Width of the first level, a power of two */
    uint32_t height;                /**< Height of the first level, a power of two */
    uint32_t levels;                /**< Levels down to one texel */
    int64_t stamp;                  /**< Cull pass the pyramid was last used in */
    int64_t freeze;                 /**< Frame that captured the camera of the frozen view whose
                                     *   pyramid it is, which is built once, 0 for the others */
    bool built;                     /**< The pyramid was built */
    WGPUTexture texture;            /**< R32Float texture with every level */
    WGPUTextureView view;           /**< View of every level, read by the cull pass */
    WGPUTextureView mips[BOX_GPU_HIZ_LEVELS]; /**< View of each level */
    WGPUBindGroup reduce[BOX_GPU_HIZ_LEVELS]; /**< Reduces the level below into each level */
    box_gpu_group_t first;          /**< Reduces the depth into its first levels, made on use */
} box_gpu_hiz_t;

/** A buffer of history words, at most one storage binding window large */
typedef struct box_gpu_hiz_page_t {
    WGPUBuffer buffer;              /**< The words, zero when created */
    uint32_t capacity;              /**< Words of the buffer */
    uint32_t used;                  /**< Words handed out to ranges */
    box_gpu_group_t group;          /**< Binds the words and the pyramid for the cull pass */
} box_gpu_hiz_page_t;

/** Which instances a view drew in its previous frame, one word per instance slot.
 *
 * Each instance page the view draws from has a range of words indexed by page slot, 0 for an
 * instance that was drawn, which grows with the page.
 *
 * A range is only a guess for the early phase: after a slot moved, a run of a batch moved to
 * other slots (it reads the words those slots had) or a page was replaced, the late phase still
 * tests and draws every instance the early phase missed.
 */
typedef struct box_gpu_cull_history_t {
    ecs_vec_t pages;                /**< box_gpu_hiz_page_t, each bound whole as storage */
    ecs_map_t ranges;               /**< Instance page handle to page, offset and words */
    int64_t stamp;                  /**< Cull pass the view was last culled in */
} box_gpu_cull_history_t;

/** Frustums of a cull group at most, one bit each of the u32 mask of a job */
#define BOX_GPU_CULL_GROUP_VIEWS (32)

/** Flag of a frustum that draws only shadow casters: opaque mesh batches that cast shadows */
#define BOX_GPU_CULL_CASTERS (1u << 0)

/** Flag of a frustum that tests the smallest projected size */
#define BOX_GPU_CULL_SIZE (1u << 1)

/** Flag of a frustum with an occlusion history, culled in an early and a late phase */
#define BOX_GPU_CULL_HISTORY (1u << 2)

/** Flag of a frustum of probe captures: the batches baked into the captures */
#define BOX_GPU_CULL_BAKE (1u << 3)

/** Flag of a frustum that draws nothing, a camera without a depth range */
#define BOX_GPU_CULL_EMPTY (1u << 4)

/** Flag of a frustum of a planar reflection: the 3D meshes of the scene and of its view that
 * are not transmissive, without occlusion */
#define BOX_GPU_CULL_REFLECT (1u << 5)

/** Flag of a frustum that skips the batches whose world bounds (box_render_batch_t.bounds) are
 * outside it or too small in it, CullSettings.bounds */
#define BOX_GPU_CULL_BOUNDS (1u << 6)

/** Flag of a caster frustum of a cascade that keeps its render and adds the casters its receiver
 * mask did not hold yet: its draws keep few instances, so whatever pooled draws can draw pools */
#define BOX_GPU_CULL_DELTA (1u << 7)

/** Flag of a caster frustum of a cascade with a receiver mask, culled in the late phase of its
 * view, after the masks: the late jobs of the view test it with the frustum of the view, so each
 * instance is read once */
#define BOX_GPU_CULL_DEFERRED (1u << 8)

/** Bytes between the uniforms of two dispatches, the dynamic offset alignment of webgpu */
#define BOX_GPU_CULL_STRIDE (256)

/** Invocations of a workgroup of the cull shader */
#define BOX_GPU_CULL_GROUP (64)

/** Words of indexed indirect draw arguments: index count, instance count, firstIndex, baseVertex
 * and firstInstance */
#define BOX_GPU_INDIRECT_ARGS (5)

/** Words of the arguments of a draw of the cull pass: its indexed indirect draw arguments, then
 * the surface asset base of its mesh, which the cull pass writes with baseVertex into the visible
 * entries of the draw (box_gpu_visible_t, ARGS of cull.wgsl) */
#define BOX_GPU_DRAW_ARGS (6)

/** Word of the surface asset base in the arguments of a draw */
#define BOX_GPU_DRAW_ASSETS (5)

/** Scan words of a workgroup of a parallel dispatch: two mask words and its count or offset */
#define BOX_GPU_CULL_SCAN_WORDS (3)

/** Phase of a dispatch without occlusion: draw what is in the frustum */
#define BOX_GPU_CULL_PHASE_ALL (0)

/** Phase that draws what is in the frustum and was drawn the previous frame */
#define BOX_GPU_CULL_PHASE_EARLY (1)

/** Phase that draws what is in the frustum, not hidden and not drawn early */
#define BOX_GPU_CULL_PHASE_LATE (2)

/** Bytes of the frustums of a cull group in the uniforms, a multiple of the uniform stride */
#define BOX_GPU_CULL_FRUSTUMS_SIZE \
    ((uint32_t)sizeof(box_gpu_cull_frustum_t) * BOX_GPU_CULL_GROUP_VIEWS)

/** A frustum the cull pass tests instances against: a view, or a cascade of its shadows */
typedef struct box_gpu_cull_view_t {
    ecs_entity_t view;              /**< Entity of the view */
    int32_t slot;                   /**< Slot of the view in the view buffer */
    int32_t cascade;                /**< Cascade of its shadow map, -1 for the view itself */
    int32_t first_draw;             /**< First of its draws */
    int32_t draw_count;             /**< Batches it draws */
    uint32_t flags;                 /**< BOX_GPU_CULL_CASTERS, _SIZE, _HISTORY, _BAKE, _EMPTY,
                                     *   _DELTA, _DEFERRED */
    uint32_t counter;               /**< Index of its counters */
    box_gpu_hiz_t *hiz;             /**< Pyramid of a view that culls by occlusion, else NULL */
    bool report;                    /**< Its counts become the CullStatus, false for captures */
    int32_t skipped;                /**< Batches it does not draw by their bounds */
    int32_t skipped_untested;       /**< Instances of those without a job, which count as tested
                                     *   and frustum culled; the job of the frustum with a
                                     *   history still runs, so the GPU counts those */
} box_gpu_cull_view_t;

/** Key of a cull view in box_gpu_cull_t::view_index, by its slot and cascade */
#define BOX_GPU_CULL_VIEW_KEY(slot, cascade) \
    (((uint64_t)(uint32_t)(slot) << 32) | (uint64_t)(uint32_t)(cascade))

/** A batch a cull view draws: where its visible instances and its draw arguments are */
typedef struct box_gpu_cull_draw_t {
    int32_t batch;                  /**< Index of the batch in the packet */
    uint32_t args;                  /**< Index of its indexed indirect draw arguments */
    uint32_t late;                  /**< Arguments of its late phase, UINT32_MAX for none */
    uint32_t page;                  /**< Page that holds its visible slots */
    uint32_t base;                  /**< First of its entries in the visible slots of the page */
    uint32_t first;                 /**< First slot of the instances it tests in the instance
                                     *   page, unused when its batch is listed */
    uint32_t count;                 /**< Instances it tests */
    bool skip;                      /**< Its cull view skips the batch by bounds: passes request its
                                     *   pipelines but record no draw. Only a frustum with a history
                                     *   has its arguments, else args and late are UINT32_MAX */
    uint32_t lod;                   /**< First draw arguments of its levels, UINT32_MAX for level 0
                                     *   only: levels for the early or only phase, then with a late
                                     *   phase levels for the late and levels for both (merged) */
    uint32_t lod_base;              /**< First entry of its levels in the visible slots: levels runs
                                     *   of lod_stride entries for the early or only phase; with a
                                     *   late phase levels runs of count entries for it follow */
    uint32_t lod_stride;            /**< Entries of a run of the early or only phase, count, or
                                     *   twice count with a late phase, which appends to it */
    int32_t levels;                 /**< Levels it draws, 0 for none */
    int32_t first_level;            /**< First level a pass draws: 1 for a shadow caster
                                     *   frustum, whose level job never picks the first */
    bool merged;                    /**< The late phase ran, so the merged arguments draw what
                                     *   both phases kept */
    uint32_t pool[BOX_LOD_LEVELS_MAX]; /**< Pool plus one each level, or the mesh without levels,
                                     *   draws in, 0 for none (box_gpu_cull_pool_t) */
} box_gpu_cull_draw_t;

/** Runs of a pool, one per phase a draw reads: the early or only phase, the late phase, and both
 * once the late phase ran */
#define BOX_GPU_CULL_POOL_MODES (3)

/** Vertices of the largest pooled draw of placed batches: a mesh with more indices draws on its
 * own, but in a cull view of delta casters (BOX_GPU_CULL_DELTA) */
#define BOX_GPU_CULL_POOL_VERTICES (3072)

/** Vertices of the smallest pooled draw: pools draw 96 vertices doubled up to the index count */
#define BOX_GPU_CULL_POOL_SMALLEST (96)

/** One draw of the instances that the pooled batches of a cull view keep, of meshes of a page of
 * the mesh pool with indices of one class (box_gpu_cull_pools_add).
 *
 * The vertex stage pulls the vertices of each instance (pool_vertex.wgsl), so the batches share
 * a non indexed draw of the largest index count of the class instead of a draw each. */
typedef struct box_gpu_cull_pool_t {
    int32_t view;                   /**< Index of its cull view */
    uint32_t page;                  /**< Page of the visible slots of its draws */
    const box_gpu_mesh_t *mesh;     /**< A mesh of its draws, whose page it binds */
    uint32_t vertices;              /**< Vertices it draws per instance, its class */
    int32_t members;                /**< Draws and levels that draw in it */
    uint32_t args[BOX_GPU_CULL_POOL_MODES]; /**< Draw arguments of each run, UINT32_MAX for
                                     *   none */
    uint32_t base[BOX_GPU_CULL_POOL_MODES]; /**< First visible entry of each run */
    uint32_t capacity[BOX_GPU_CULL_POOL_MODES]; /**< Visible entries of each run */
    bool merged;                    /**< The late phase ran, so the draws after it read the run
                                     *   of both phases */
    uint32_t serial;                /**< Draw run that drew it last (box_gpu_draw_state_t) */
} box_gpu_cull_pool_t;

/** A dispatch of the cull pass: the parallel job of a batch of a group and phase, with the
 * frustums that draw it, or an ordered dispatch over the jobs of one instance page */
typedef struct box_gpu_cull_dispatch_t {
    uint32_t buffer;                /**< Handle of the instance page */
    uint32_t groups;                /**< Workgroups to dispatch */
    bool ordered;                   /**< One invocation per job keeps the order of its slots */
    bool late;                      /**< Runs after the early draw, against the pyramid */
    uint32_t page;                  /**< Page that holds the visible slots of its jobs */
    WGPUBindGroup history;          /**< History page and pyramid, NULL for those of the group */
    uint32_t first;                 /**< Its job */
    uint32_t uniform;               /**< Byte offset of the uniforms of an ordered dispatch */
    uint32_t mask;                  /**< Frustums of the group that draw a parallel job */
    int32_t first_entry;            /**< First of the draws of its frustums in entries, in the
                                     *   order of their bits */
    uint32_t scan;                  /**< First scan word of a parallel job, then those of each
                                     *   of its frustums in the order of their bits */
} box_gpu_cull_dispatch_t;

/** The parallel jobs of one cull group, phase and page that one cull_scan and one cull_write
 * dispatch finish, per (job, frustum) entry */
typedef struct box_gpu_cull_table_t {
    int32_t group;                  /**< Index of the cull group */
    bool late;                      /**< Phase of its jobs */
    uint32_t page;                  /**< Page of its jobs */
    uint32_t uniform;               /**< Byte offset of its uniforms in the uniform buffer */
    uint32_t buffer;                /**< An instance page of its jobs, for group 1 */
    uint32_t entries;               /**< (job, frustum) entries, the workgroups of cull_scan */
    uint32_t groups;                /**< Workgroups of its jobs, those of cull_write */
} box_gpu_cull_table_t;

/** One cull_instances dispatch over consecutive parallel jobs of a table that share an
 * instance page and a history */
typedef struct box_gpu_cull_run_t {
    int32_t group;                  /**< Index of the cull group */
    bool late;                      /**< Phase of its jobs */
    uint32_t page;                  /**< Page of its jobs */
    uint32_t uniform;               /**< Its part of the workgroup list, then the byte offset of
                                     *   its uniforms */
    uint32_t buffer;                /**< Instance page of its jobs, bound as group 1 */
    WGPUBindGroup history;          /**< History page and pyramid, NULL for those of the group */
    uint32_t groups;                /**< Workgroups of its jobs */
} box_gpu_cull_run_t;

/** Range of instances of one batch the cull shader tests, as in Job of cull.wgsl */
typedef struct box_gpu_cull_job_t {
    uint32_t first;                 /**< First slot in the instance page */
    uint32_t count;                 /**< Slots to test */
    uint32_t args;                  /**< Draw arguments of an ordered job */
    uint32_t base;                  /**< First entry an ordered job writes in the visible slots */
    float center[3];                /**< Center of the mesh bounds */
    uint32_t history;               /**< First history word of its page, UINT32_MAX for none */
    float extent[3];                /**< Half size of the mesh bounds */
    uint32_t list;                  /**< 1 when first indexes the slot lists, 0 for a range */
    uint32_t mask;                  /**< Frustums of its group that draw a parallel job */
    uint32_t fixture;               /**< 1 for a batch of LightFixture shapes: a frustum with a
                                     *   light inside the world box of an instance skips it */
    uint32_t exclude;               /**< Page slot plus one of the instance no frustum of the
                                     *   group draws, the shape of a planar reflection, 0 for
                                     *   none */
    uint32_t reach;                 /**< Bits of the float world distance the vertices of a
                                     *   batch with a WindSway move at most, which the world box
                                     *   of each instance grows by; 0 for other batches */
    float range[4];                 /**< DrawRange near, far and fade, all 0 for none: instances out
                                     *   of range of the uniforms' camera are culled; w: levels a
                                     *   level job adds to the camera's level, without crossfade */
    uint32_t surfaces;              /**< 1 for a batch whose bounds hold those of the parametric
                                     *   surfaces of its instances: an instance with a surface is
                                     *   tested with its own local bounds, 0 for the others */
    uint32_t pad[3];                /**< Zero, the size of Job in cull.wgsl */
} box_gpu_cull_job_t;

/** Workgroups along x of a cull_lod dispatch at most; each one strides over the instances */
#define BOX_GPU_CULL_LOD_PARTS (256)

/** Jobs of a cull_lod dispatch at most, its workgroups along y: the WebGPU dispatch size limit */
#define BOX_GPU_CULL_LOD_JOBS (65535)

/** A job of the cull_lod dispatch: sorts the instances one draw of a cull view kept in a phase into
 * the runs of its levels (cull_lod of cull.wgsl). Uses the fields of its job as follows. range is 0
 * or the DrawRange of the batch, whose passes dither to crossfade levels (LodSettings.fade).
 *
 * first is the draw's first visible entry, count its instances at most, args its draw arguments,
 * center and extent its mesh bounds, mask its levels; base is the first visible entry of its level
 * runs, history the entries of a run and list the first draw arguments of its levels.
 *
 * fixture is the first merged arguments plus one, 0 for none, and for a late job exclude is the
 * first entry of the early runs plus one and reach their entries, which it appends to at the merged
 * count. */
typedef struct box_gpu_cull_lod_job_t {
    box_gpu_cull_job_t job;         /**< The job as the shader reads it */
    int32_t group;                  /**< Index of its cull group */
    bool late;                      /**< Runs after the late cull phase */
    uint32_t page;                  /**< Page that holds the visible slots of the draw */
    uint32_t buffer;                /**< Handle of the instance page of the draw */
    bool delta;                     /**< A pool job of a cull view of delta casters, whose runs
                                     *   keep few instances: one workgroup appends each */
} box_gpu_cull_lod_job_t;

/** One cull_lod dispatch over consecutive level jobs of a cull group and phase that share a
 * page and an instance page */
typedef struct box_gpu_cull_lod_t {
    int32_t group;                  /**< Index of the cull group */
    bool late;                      /**< Phase of its jobs */
    uint32_t page;                  /**< Page of its jobs */
    uint32_t buffer;                /**< Instance page of its jobs, bound as group 1 */
    uint32_t first;                 /**< Its first job in lod_jobs */
    uint32_t count;                 /**< Its jobs, the workgroups along y */
    uint32_t parts;                 /**< Workgroups along x */
    uint32_t uniform;               /**< Byte offset of its uniforms */
} box_gpu_cull_lod_t;

/** A frustum of a cull group in the uniforms, as in Frustum of cull.wgsl */
typedef struct box_gpu_cull_frustum_t {
    vec4 planes[6];                 /**< World space planes, inside where non negative */
    vec4 clip_w;                    /**< Row of the view projection that gives clip w */
    vec4 size;                      /**< Pixels per unit at w 1, smallest size, w guard, unused */
    uint32_t flags[4];              /**< First word of its counters in the argument buffer,
                                     *   set by the upload, its flags, the first word of its
                                     *   receiver mask plus one (0 for none), unused */
    vec4 light;                     /**< World position of the light of a shadow tile, w 1, w 0
                                     *   for a frustum without a light */
    vec4 axes[2];                   /**< Rows of the light space x and y of a cascade with a
                                     *   receiver mask */
} box_gpu_cull_frustum_t;

/** A frustum a cull group is built with */
typedef struct box_gpu_cull_desc_t {
    ecs_entity_t view;              /**< Entity of the view it culls for, 0 for captures */
    int32_t slot;                   /**< Slot of the view in the view buffer */
    int32_t cascade;                /**< Cascade of its shadow map, -1 for the view itself */
    int32_t index;                  /**< Index of the view in the packet, whose own batches it
                                     *   draws, -1 for none */
    uint32_t flags;                 /**< BOX_GPU_CULL_CASTERS, _SIZE, _HISTORY, _BAKE, _EMPTY,
                                     *   _DELTA, _DEFERRED */
    bool report;                    /**< Its counts become the CullStatus of the view */
    box_gpu_cull_frustum_t frustum; /**< Its planes and smallest size */
} box_gpu_cull_desc_t;

/** Uniforms of one cull dispatch, as in Cull of cull.wgsl; the frustums of its group are
 * bound next to them */
typedef struct box_gpu_cull_uniforms_t {
    uint32_t jobs[4];               /**< First job, jobs, phase, frustum of an ordered dispatch */
    mat4 view_proj;                 /**< World to clip space of the view */
    uint32_t hiz[4];                /**< Pyramid width, height and levels, 0 levels for none */
    uint32_t scan[4];               /**< Table entries, their count, workgroup list, workgroups */
    float camera[4];                /**< World position of the camera that picks the levels of
                                     *   detail and measures the draw ranges, w 1; w 0 for a group
                                     *   without a camera, which culls no instance by its range */
    float lod[4];                   /**< LodSettings.fade, then the distance at which level i
                                     *   starts for levels 1 to 3, LodSettings.distances */
    int32_t origin[4];              /**< The render origin, which the world positions are
                                     *   relative to, as box_gpu_origin_split packs it */
} box_gpu_cull_uniforms_t;

/** The frustums one pass of the cull shader tests together: a view of a target and the
 * cascades of its shadows, frustum 0 being the view, or the frustum of probe captures */
typedef struct box_gpu_cull_group_t {
    int32_t slot;                   /**< Slot of its view in the view buffer */
    bool casters;                   /**< It holds cascades culled in the late phase against
                                     *   receiver masks (BOX_GPU_CULL_DEFERRED) */
    int32_t first_view;             /**< First of its cull views */
    int32_t view_count;             /**< Its cull views, at most BOX_GPU_CULL_GROUP_VIEWS */
    int32_t first_dispatch;         /**< First of its dispatches */
    int32_t dispatch_count;         /**< Its dispatches, parallel jobs and ordered ones */
    uint32_t frustums;              /**< Byte offset of its frustums in the uniform buffer */
    bool occlusion;                 /**< A frustum has a history: an early and a late phase */
    box_gpu_cull_uniforms_t base;   /**< Uniforms of its view: view projection and pyramid */
    WGPUBindGroup history;          /**< History and pyramid of its view, or the empty ones */
} box_gpu_cull_group_t;

/** What a view culled in a target, kept until its counters are read back */
typedef struct box_gpu_cull_record_t {
    ecs_entity_t view;              /**< Entity of the view */
    int32_t tested;                 /**< Instances it tested */
    int32_t untested;               /**< Instances of the batches it skipped by their bounds
                                     *   without testing them, frustum culled */
    int32_t skipped;                /**< Batches it skipped by their bounds */
    int32_t casters_skipped;        /**< Batches its cascades skipped by their bounds */
    uint32_t counter;               /**< Index of its counters */
} box_gpu_cull_record_t;

/** The transmissive instances of a view in a frame and how many of them its cull pass kept */
typedef struct box_gpu_cull_glass_t {
    ecs_entity_t view;              /**< Entity of the view */
    int64_t frame;                  /**< Frame of the packet */
    int32_t tested;                 /**< Transmissive instances the view tested */
    int32_t visible;                /**< Those its cull pass drew */
    int32_t first;                  /**< First of its draw arguments in glass_args of a copy */
    int32_t count;                  /**< Its draw arguments there */
} box_gpu_cull_glass_t;

/** A copy of the cull counters of a target on its way back to the main thread */
typedef struct box_gpu_cull_readback_t {
    box_gpu_readback_t copy;        /**< Mappable copy of the counters and draw arguments */
    ecs_vec_t records;              /**< box_gpu_cull_record_t of the views */
    ecs_vec_t view_args;            /**< uint32_t, draw arguments the views drew with */
    ecs_vec_t shadow_args;          /**< uint32_t, draw arguments the cascades drew with */
    ecs_vec_t glass;                /**< box_gpu_cull_glass_t of the views with transmissive
                                     *   draws, visible not yet counted */
    ecs_vec_t glass_args;           /**< uint32_t, draw arguments of those draws, by view */
    uint64_t args_offset;           /**< Byte offset of the draw arguments after the counters */
    uint32_t args_words;            /**< Words of draw arguments copied, 0 for none */
} box_gpu_cull_readback_t;

/** Visible slots and slot lists of a group of draws, each bound whole as storage */
typedef struct box_gpu_cull_page_t {
    WGPUBuffer visible;             /**< Slots of the visible instances of its draws */
    WGPUBuffer lists;               /**< Slots of its listed jobs in draw order */
    WGPUBuffer scan;                /**< Masks, counts and offsets of the workgroups culling it */
    uint64_t visible_size;          /**< Bytes of the visible buffer */
    uint64_t lists_size;            /**< Bytes of the list buffer */
    uint64_t scan_size;             /**< Bytes of the scan buffer */
    uint32_t scan_used;             /**< Scan words its parallel dispatches and tables use */
    uint32_t table_base;            /**< First scan word of its tables */
    ecs_vec_t table_data;           /**< uint32_t, its tables and workgroup lists */
    ecs_vec_t list_data;            /**< uint32_t, the slot lists of the target */
    box_gpu_written_t table_written; /**< Tables last written to the scan buffer */
    box_gpu_written_t list_written; /**< Slot lists last written to the list buffer */
    uint32_t used;                  /**< Visible slots its draws use in the target */
    box_gpu_group_t group;          /**< Binds the shared buffers and its own */
} box_gpu_cull_page_t;

/** Slots of one page of visible slots or history words: the 128 MiB storage binding every
 * WebGPU device supports, in 4 byte words */
#define BOX_GPU_CULL_WINDOW ((uint32_t)((128u << 20) / sizeof(uint32_t)))

/** Copies of the cull counters in flight at most */
#define BOX_GPU_CULL_READBACKS (4)

/** A batch of the packet, or a run of an ordered batch, in the order the cull groups add their
 * draws */
typedef struct box_gpu_cull_sort_t {
    int32_t phase;                  /**< Phase of the batch, see box_gpu_cull_phase */
    int32_t batch;                  /**< Index of the batch in the packet */
    int32_t run;                    /**< Index of the run of an ordered batch in the packet, -1
                                     *   for a batch drawn whole */
    uint64_t state;                 /**< Pipeline state of an opaque mesh batch, else 0 */
    uint64_t material;              /**< Binding of its material group, else 0 */
} box_gpu_cull_sort_t;

/** The compute pipelines of the cull shader, in the set of box_gpu_cull_t */
typedef enum box_gpu_cull_pipeline_t {
    BOX_GPU_CULL_PARALLEL,          /**< Tests one instance per invocation */
    BOX_GPU_CULL_ORDERED,           /**< Tests one job per invocation, keeping slot order */
    BOX_GPU_CULL_SCAN,              /**< Turns the workgroup counts of a dispatch into offsets */
    BOX_GPU_CULL_WRITE,             /**< Writes the drawn slots of a dispatch at their offsets */
    BOX_GPU_CULL_LOD,               /**< Sorts the drawn slots of a draw into its levels */
    BOX_GPU_CULL_POOL,              /**< Appends the drawn slots of a draw to its pool */
    BOX_GPU_HIZ_FIRST,              /**< Reduces the depth into the first level of a pyramid */
    BOX_GPU_HIZ_REDUCE,             /**< Reduces a level of a pyramid into the next */
    BOX_GPU_CULL_PIPELINES          /**< Pipelines of the set */
} box_gpu_cull_pipeline_t;

/** The compute pipelines of the receivers shader, in the set of box_gpu_receivers_t */
typedef enum box_gpu_receivers_pipeline_t {
    BOX_GPU_RECEIVERS_REDUCE,       /**< Finds the nearest and farthest depth of each block of
                                     *   pixels of a view */
    BOX_GPU_RECEIVERS_BLOCKS,       /**< Marks the texels of the receiver masks of a view the
                                     *   blocks of its surfaces hold */
    BOX_GPU_RECEIVERS_WIDE,         /**< Marks the texels of the surfaces of the blocks whose
                                     *   bounds cover many */
    BOX_GPU_RECEIVERS_STORE,        /**< Copies the receiver masks of a view into the texture */
    BOX_GPU_RECEIVERS_FILL,         /**< Fills the receiver masks of a view that drew no depth */
    BOX_GPU_RECEIVERS_GRASS,        /**< Marks the texels the grass blades of a view cover */
    BOX_GPU_RECEIVERS_BLENDED,      /**< Finds the blocks of a view with blended surfaces */
    BOX_GPU_RECEIVERS_HIZ,          /**< Marks the texels of the receiver masks of a view its
                                     *   opaque surfaces fall in from its depth pyramid */
    BOX_GPU_RECEIVERS_PIPELINES     /**< Pipelines of the set */
} box_gpu_receivers_pipeline_t;

/** Texels of the receiver mask of a cascade along each axis, as RECEIVER_TEXELS of
 * include/receivers.wgsl */
#define BOX_GPU_RECEIVER_TEXELS (256)

/** Words of the receiver mask of a cascade, as RECEIVER_WORDS of include/receivers.wgsl */
#define BOX_GPU_RECEIVER_WORDS (BOX_GPU_RECEIVER_TEXELS * BOX_GPU_RECEIVER_TEXELS / 32)

/** Words of a row of the receivers texture, as RECEIVER_STRIDE of include/receivers.wgsl */
#define BOX_GPU_RECEIVER_STRIDE (64)

/** Words of the receiver masks of a view, one per cascade */
#define BOX_GPU_RECEIVER_VIEW_WORDS (BOX_GPU_RECEIVER_WORDS * BOX_RENDER_SHADOW_CASCADES)

/** Uniforms of the receiver masks of a view, as Receivers of include/receivers.wgsl */
typedef struct box_gpu_receivers_uniforms_t {
    mat4 cascades[BOX_RENDER_SHADOW_CASCADES]; /**< World space to the light space of each
                                     *   cascade */
    mat4 clip[BOX_RENDER_SHADOW_CASCADES]; /**< Clip space of the view to the light space of
                                     *   each cascade */
    float plane[4];                 /**< Plane of the view depth of the shadow distance */
    float plane_clip[4];            /**< That plane in clip space of the view */
    float world_w[4];               /**< Row of the w of a world position from a clip space
                                     *   position of the view */
    uint32_t info[4];               /**< Cascades, first word of its masks, first row of its
                                     *   masks in the texture, the shadow distance as bits */
    uint32_t grow[4];               /**< Texels each mask grows by around a surface */
    uint32_t kept[4];               /**< 1 for a cascade that keeps its render */
    float depth[4];                 /**< Clip depth of each cascade per half extent */
    float edge[4];                  /**< Margin of the boxes of the cascades and the band their
                                     *   lookups blend into the next one over */
    float slack[4];                 /**< Half extents of each cascade a position can be off from
                                     *   the edge of its box and still have a lookup pick it */
    float scale[4];                 /**< Half extents of each cascade per world unit */
} box_gpu_receivers_uniforms_t;

/** Bytes between the uniforms of the receiver masks of two views, the dynamic offset alignment */
#define BOX_GPU_RECEIVERS_STRIDE (768u)

/** The receiver masks of a view in the target being rendered */
typedef struct box_gpu_receivers_view_t {
    int32_t slot;                   /**< Slot of the view in the view buffer */
    int32_t cascades;               /**< Its cascades, a mask each */
} box_gpu_receivers_view_t;

/** The receiver masks of the views of the target being rendered: what their cascades draw is
 * culled to the casters whose shadow falls on a surface the view drew in its depth prepass, or
 * on a blended surface it draws in front of that depth */
typedef struct box_gpu_receivers_t {
    WGPUBindGroupLayout layout;     /**< Binds the uniforms, depths, masks and texture */
    WGPUPipelineLayout pipeline_layout; /**< Pipeline layout of the mask passes */
    WGPUBindGroupLayout grass_layout; /**< Binds the uniforms, masks and the blades and counters
                                     *   of a Grass */
    WGPUPipelineLayout grass_pipeline_layout; /**< Pipeline layout of the grass marks */
    box_gpu_compute_set_t pipelines; /**< Pipeline of each box_gpu_receivers_pipeline_t */
    ecs_vec_t placed;               /**< box_gpu_grass_placed_t of the view being marked */
    WGPUBuffer masks;               /**< uint32_t, the masks of the views,
                                     *   BOX_GPU_RECEIVER_VIEW_WORDS each */
    uint64_t masks_size;            /**< Bytes of the mask buffer */
    WGPUBuffer blocks;              /**< Nearest and farthest depth of each block of 8 by 8
                                     *   pixels of the view being marked */
    uint64_t blocks_size;           /**< Bytes of the block buffer */
    WGPUBuffer wide;                /**< Count, then the blocks whose bounds cover many texels */
    uint64_t wide_size;             /**< Bytes of the wide block buffer */
    WGPUBuffer wide_args;           /**< Indirect dispatch arguments of the wide blocks */
    WGPUBuffer no_args;             /**< Bound in place of wide_args by the passes that do not
                                     *   write it */
    WGPUBuffer uniforms;            /**< box_gpu_receivers_uniforms_t per view */
    uint64_t uniforms_size;         /**< Bytes of the uniform buffer */
    WGPUTexture texture;            /**< R32Uint, the masks the cull pass reads,
                                     *   BOX_GPU_RECEIVER_STRIDE words wide */
    WGPUTextureView view;           /**< View of the texture */
    uint32_t rows;                  /**< Rows of the texture */
    WGPUTexture depth;              /**< Depth the blended surfaces of a view draw into
                                     *   (box_gpu_receivers_depth) */
    WGPUTextureView depth_view;     /**< View of that depth */
    uint32_t depth_width;           /**< Width of that depth */
    uint32_t depth_height;          /**< Height of that depth */
    WGPUBuffer no_kept;             /**< Kept masks of a view without a cascade store */
    WGPUTexture no_depth;           /**< Depth the fill pass binds */
    WGPUTextureView no_depth_view;  /**< View of that depth */
    ecs_vec_t views;                /**< box_gpu_receivers_view_t of the target */
    ecs_vec_t uniform_data;         /**< Bytes of the uniforms */
    ecs_vec_t groups;               /**< box_gpu_cached_group_t of the mask passes */
    ecs_vec_t grass_groups;         /**< box_gpu_cached_group_t of the grass marks */
} box_gpu_receivers_t;

/** Cull pass state: the frustums, draws and buffers of the target being rendered */
typedef struct box_gpu_cull_t {
    WGPUBindGroupLayout layout;     /**< Bind group layout of the cull pass */
    WGPUBindGroupLayout history_layout; /**< Binds the history and pyramid of a cull view */
    WGPUPipelineLayout pipeline_layout; /**< Pipeline layout of the cull pass */
    box_gpu_compute_set_t pipelines; /**< Pipeline of each box_gpu_cull_pipeline_t */
    WGPUBindGroupLayout hiz_first_layout; /**< Binds the depth and the first level */
    WGPUSampler hiz_sampler;        /**< Nearest, clamping sampler the depth is gathered with */
    WGPUBindGroupLayout hiz_reduce_layout; /**< Binds a level and the level above it */
    WGPUPipelineLayout hiz_first_pipeline_layout; /**< Pipeline layout of the first level */
    WGPUPipelineLayout hiz_reduce_pipeline_layout; /**< Pipeline layout of the other levels */
    WGPUBuffer uniforms;            /**< box_gpu_cull_uniforms_t per dispatch */
    WGPUBuffer jobs;                /**< box_gpu_cull_job_t */
    WGPUBuffer args;                /**< Indexed indirect draw arguments, per draw, then the
                                     *   counters of the cull views from counter_base */
    uint64_t uniforms_size;         /**< Bytes of the uniform buffer */
    uint64_t jobs_size;             /**< Bytes of the job buffer */
    uint64_t args_size;             /**< Bytes of the argument buffer */
    uint32_t counter_base;          /**< Word of the argument buffer where the counters of the
                                     *   cull views start, after the draw arguments: drawn,
                                     *   frustum culled and range culled instances per view */
    box_gpu_written_t uniforms_written; /**< Uniforms last written to the uniform buffer */
    box_gpu_written_t jobs_written; /**< Jobs last written to the job buffer */
    ecs_vec_t pages;                /**< box_gpu_cull_page_t, kept between targets */
    int32_t page_count;             /**< Pages the draws of the target use */
    bool bound;                     /**< A pass uploaded its buffers and bound its pages */
    WGPUBuffer empty_history;       /**< History of the cull views without occlusion */
    WGPUTextureView empty_hiz_view; /**< Pyramid of the cull views without occlusion */
    WGPUTexture hiz_spare;          /**< Layers written instead of the levels past the last of a
                                     *   pyramid by a dispatch of BOX_GPU_HIZ_STEP levels */
    WGPUTextureView hiz_spares[BOX_GPU_HIZ_STEP - 1]; /**< View of each spare layer */
    WGPUBindGroup empty_group;      /**< Binds the empty history and pyramid */
    ecs_map_t pyramids;             /**< Render size to box_gpu_hiz_t */
    ecs_map_t frozen;               /**< Frozen view to its box_gpu_hiz_t */
    int64_t stamp;                  /**< Cull passes begun, ages histories and pyramids */
    box_gpu_cull_readback_t readbacks[BOX_GPU_CULL_READBACKS]; /**< Counter copies */
    int64_t triangle_frame;         /**< Frame of the last read back whose triangles counted */
    ecs_vec_t status;               /**< box_render_cull_status_t, under the lock of the gpu */
    ecs_vec_t glass;                /**< box_gpu_cull_glass_t, the last counts read back of each
                                     *   view with transmissive draws (box_gpu_cull_glass_hidden) */
    int64_t frame;                  /**< Frame of the packet of the target being rendered */
    ecs_vec_t views;                /**< box_gpu_cull_view_t of the target */
    ecs_map_t view_index;           /**< Index plus one in views of the first view of each
                                     *   slot and cascade, by BOX_GPU_CULL_VIEW_KEY */
    ecs_vec_t draws;                /**< box_gpu_cull_draw_t of the target */
    ecs_vec_t dispatches;           /**< box_gpu_cull_dispatch_t of the target */
    ecs_vec_t uniform_data;         /**< Bytes of the uniforms of the dispatches */
    ecs_vec_t job_data;             /**< box_gpu_cull_job_t of the target */
    ecs_vec_t arg_data;             /**< uint32_t, the draw arguments before culling */
    ecs_vec_t order;                /**< uint64_t, instance page and draw of blended draws */
    ecs_vec_t tables;               /**< box_gpu_cull_table_t of the target */
    ecs_vec_t runs;                 /**< box_gpu_cull_run_t of the target */
    ecs_vec_t groups;               /**< box_gpu_cull_group_t of the target */
    ecs_vec_t entries;              /**< int32_t, the draw of each frustum of a parallel job */
    ecs_vec_t masks;                /**< uint32_t, the frustums of the group being added that
                                     *   draw each batch of the packet */
    ecs_vec_t skips;                /**< uint32_t, the frustums of the group being added that
                                     *   skip each batch of the packet by its bounds */
    ecs_vec_t batch_order;          /**< box_gpu_cull_sort_t, every batch drawn whole and every
                                     *   run of the packet in the order of their draws, sorted
                                     *   once per packet (box_gpu_cull_order) */
    int64_t batch_order_mark;       /**< Resolve of the batches batch_order is sorted for
                                     *   (box_gpu_batches_t.mark), -1 for none */
    ecs_vec_t frustums;             /**< Frustums of the view being added */
    ecs_vec_t lod_jobs;             /**< box_gpu_cull_lod_job_t of the target, by group */
    ecs_vec_t lod_late;             /**< box_gpu_cull_lod_job_t of the late phase of the group
                                     *   being added, appended after its other jobs */
    ecs_vec_t lods;                 /**< box_gpu_cull_lod_t of the target */
    ecs_vec_t pools;                /**< box_gpu_cull_pool_t of the target */
    ecs_vec_t pool_jobs;            /**< box_gpu_cull_lod_job_t, the cull_pool jobs of the target */
    ecs_vec_t pool_runs;            /**< box_gpu_cull_lod_t, the cull_pool dispatches */
    ecs_map_t pool_index;           /**< Key to pool plus one, of the view being pooled */
    bool pooling;                   /**< The groups being added pool their draws */
    bool casters;                   /**< The groups being added hold cascades culled against
                                     *   receiver masks */
    box_gpu_receivers_t receivers;  /**< The receiver masks of the target */
    uint32_t draw_serial;           /**< Draw runs begun, the serial of the last one */
    int32_t lod_levels;             /**< Levels of detail of the group being added, 0 for none */
    uint32_t exclude_page;          /**< Instance page of the instance the jobs of the group
                                     *   being added leave out, 0 for none */
    uint32_t exclude_slot;          /**< Its slot in the page */
    WGPURenderPassEncoder mesh_pass; /**< Pass the mesh buffers below were bound in */
    WGPUBuffer mesh_vertices;       /**< Vertex buffer bound at slot 0 of mesh_pass */
    uint64_t mesh_vertex_offset;    /**< Its offset */
    WGPUBuffer mesh_visible;        /**< Visible slots bound whole in mesh_pass on a device with
                                     *   indirect-first-instance, NULL for none */
    WGPUBuffer mesh_data;           /**< Per vertex data bound at slot 2 of mesh_pass */
    uint64_t mesh_data_offset;      /**< Its offset */
    WGPUBuffer mesh_indices;        /**< Index buffer bound whole in mesh_pass */
} box_gpu_cull_t;

/** Create the layouts of the cull pass and the layout that binds instance buffers.
 *
 * @param gpu The backend
 */
void box_gpu_cull_init(
    box_gpu_t *gpu);

/** Release the pipelines, layouts and buffers of the cull pass.
 *
 * @param gpu The backend
 */
void box_gpu_cull_fini(
    box_gpu_t *gpu);

/** Create the bind group layouts of the instance pages.
 *
 * instance_layout binds the transform stream (0), mesh surface assets (1), shading stream (2),
 * surface stream (3), material table (4) and frame stream (5); transform_layout all but 2, 4
 * and 5. Only the transform stream is visible to compute.
 *
 * A plain mesh page and a 2D page have no surface stream and bind gpu->no_surfaces at 3; every
 * page but a frame page has no frame stream and binds gpu->no_frames at 5.
 *
 * @param gpu The backend
 */
void box_gpu_instance_layouts_init(
    box_gpu_t *gpu);

/** Release the bind group layouts of the instance pages.
 *
 * @param gpu The backend
 */
void box_gpu_instance_layouts_fini(
    box_gpu_t *gpu);

/** Get the bind group of an instance page for the draws of a mesh, made on first use.
 *
 * The group binds the buffer the surface assets of the mesh are in: the draws of every mesh of a
 * page of the mesh pool share one group per instance page, so a pass sets it once per instance
 * page and mesh page; a mesh with its own surface assets has a group of its own.
 *
 * The groups live with the transform stream of the page and are released when any stream of the
 * page is created again or destroyed, and every group when the material table is.
 *
 * @param gpu The backend
 * @param page Handle of the transform stream of the page, box_render_batch_t.instances
 * @param m The mesh, NULL for a pass that reads no surface assets, such as the cull
 * @param shading Bind the shading stream too (instance_layout), else transform_layout
 * @return The bind group, NULL when a stream of the page is missing or not a storage buffer
 */
WGPUBindGroup box_gpu_instance_group(
    box_gpu_t *gpu,
    uint32_t page,
    const box_gpu_mesh_t *m,
    bool shading);

/** Get the bind group of an instance page with the surface assets of a mesh like
 * box_gpu_instance_group, from the transform stream of the page the batch resolved.
 *
 * @param gpu The backend
 * @param b The transform stream of the page (box_gpu_batch_t.page), NULL for none
 * @param page Handle of the transform stream of the page
 * @param m The mesh, NULL for a pass that reads no surface assets
 * @param shading Bind the shading stream too (instance_layout), else transform_layout
 * @return The bind group, NULL without a page or when a stream of the page is missing or not a
 * storage buffer
 */
WGPUBindGroup box_gpu_page_group(
    box_gpu_t *gpu,
    box_gpu_buffer_t *b,
    uint32_t page,
    const box_gpu_mesh_t *m,
    bool shading);

/** Get the bind group of an instance page without its frame stream
 * (material_instance_layout), for the wire draws of the batches with a WindSway, as
 * box_gpu_instance_group does.
 *
 * @param gpu The backend
 * @param page Handle of the transform stream of the page, box_render_batch_t.instances
 * @param m The mesh
 * @return The bind group, NULL when a stream of the page is missing or not a storage buffer
 */
WGPUBindGroup box_gpu_instance_group_material(
    box_gpu_t *gpu,
    uint32_t page,
    const box_gpu_mesh_t *m);

/** Write the frustum planes of a clip space matrix, normalized and in world space.
 *
 * Clip space keeps -w <= x, y <= w and 0 <= z <= w; a plane without a direction, the far
 * plane of an infinite projection, becomes one that keeps everything.
 *
 * @param m World to clip space
 * @param out Receives the six planes
 */
void box_gpu_cull_planes(
    mat4 m,
    vec4 *out);

/** Forget the cull views of the previous target, before the views of a target are written.
 *
 * Also maps the counter copies of earlier targets, which have been submitted by now, publishes
 * the ones that arrived and releases the histories and pyramids nothing used for a while.
 *
 * @param gpu The backend
 * @param packet The packet the target belongs to
 */
void box_gpu_cull_begin(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Add the frustums of a view: the view itself and every cascade of its shadows that renders in
 * the packet (box_gpu_shadow_renders), a kept cascade culls nothing.
 *
 * With levels of detail (LodSettings) each frustum sorts what it keeps of a batch with levels
 * into the draws of its levels, picked by the distance from the camera of the view, so the
 * cascades draw the levels of the view.
 *
 * @param gpu The backend
 * @param t The target
 * @param packet The packet
 * @param index Index of the view in the packet
 * @param slot Slot of the view in the view buffer
 * @param lens Camera the view culls with
 * @param u Uniforms of the view, with its cascade matrices
 */
void box_gpu_cull_add(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_packet_t *packet,
    int32_t index,
    int32_t slot,
    const box_gpu_lens_t *lens,
    const box_gpu_view_uniforms_t *u);

/** Add the cull view of a planar reflection of a view, a group of its own: the 3D meshes of the
 * scene of the view and of the view itself that are not transmissive, but the shape of the plane.
 *
 * They are tested against the mirrored frustum and the smallest size of the view, not by occlusion.
 * The levels of detail of the view are picked by the distance from the mirrored camera.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param index Index of the view in the packet
 * @param slot Slot of the reflection in the view buffer, which identifies its cull view
 * @param view_proj World to clip space of the reflection, with its oblique near plane
 * @param camera World position of the mirrored camera
 * @param pixels Pixels per unit at w 1 of the reflection image
 * @param exclude_page Handle of the instance page of the shape of the plane, 0 for none
 * @param exclude_slot Slot of that shape in the page
 */
void box_gpu_cull_reflect_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    int32_t index,
    int32_t slot,
    mat4 view_proj,
    const float *camera,
    float pixels,
    uint32_t exclude_page,
    uint32_t exclude_slot);

/** Add the tiles of a shadow atlas as cull groups of shadow casters of its scene, at most
 * BOX_GPU_CULL_GROUP_VIEWS frustums per group; octant o of tile i is cascade
 * BOX_GPU_ATLAS_FRUSTUM(i, o) of the slot, a spot light tile only having octant 0.
 *
 * A spot light tile culls by the frustum of its matrix, each octant of a point light tile by
 * the 6 planes of its part of the box around the sphere of its range
 * (box_render_shadow_octant_planes), as the multi view cull only tests planes.
 *
 * With a smallest size, a caster whose sphere covers fewer texels of a tile is left out of it,
 * measured by the projection of a spot light tile or by the texels per radian of the octahedral
 * map of a point light tile.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param scene Scene of the casters
 * @param slot Slot that identifies the cull views of the atlas
 * @param tiles The tiles, whose matrices give the frustums
 * @param renders Whether each tile renders, NULL for every tile; a tile that does not is left
 * out of the cull, so it has no cull view
 * @param count Tiles
 * @param min_texels Smallest projected size in texels of a caster, 0 for none
 */
void box_gpu_cull_casters_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    ecs_entity_t scene,
    int32_t slot,
    const box_render_shadow_tile_t *tiles,
    const bool *renders,
    int32_t count,
    float min_texels);

/** Count the bits of a mask.
 *
 * @param mask The mask
 * @return Its set bits
 */
uint32_t box_gpu_cull_bits(
    uint32_t mask);

/** Pool the draws of the placed batches of the cull views of a group of a view, and those of
 * every poolable batch of its cull views of delta casters (BOX_GPU_CULL_DELTA): the draws, or
 * levels, whose meshes share a page and a class of index counts and whose batches bind alike
 * draw in one pool (box_gpu_cull_pool_t), only while pooling is set (box_gpu_cull_add).
 *
 * Their runs append to the runs of the pool in cull_pool jobs; a pool of fewer than two draws or
 * that does not fit the page of their visible slots is left out.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param group Index of the cull group
 */
void box_gpu_cull_pools_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    int32_t group);

/** Mark the pools of a cull view as read after its late phase ran.
 *
 * @param gpu The backend
 * @param view Index of the cull view
 */
void box_gpu_cull_pools_merged(
    box_gpu_t *gpu,
    int32_t view);


/** Append a block of cull uniforms, padded to the dynamic offset alignment.
 *
 * @param c The cull state
 * @param data The uniforms
 * @param size Bytes of the uniforms
 * @return Byte offset of the block in the uniform buffer
 */
uint32_t box_gpu_cull_uniform(
    box_gpu_cull_t *c,
    const void *data,
    uint32_t size);

/** Write the uniforms, jobs and draw arguments of the cull views of a target.
 *
 * @param gpu The backend
 */
void box_gpu_cull_upload(
    box_gpu_t *gpu);

/** Forget the cull views, before the cull views of a batch of probe captures are added.
 *
 * @param gpu The backend
 */
void box_gpu_cull_reset(
    box_gpu_t *gpu);

/** Get the local bounds the cull jobs of a batch test its instances with: those of the batch
 * for parametric surfaces (bounded), whose mesh vertices are surface parameters, else those of
 * its mesh.
 *
 * @param gpu The backend
 * @param b The batch
 * @param center Receives the center
 * @param extent Receives the half size
 */
void box_gpu_batch_bounds(
    const box_gpu_t *gpu,
    const box_render_batch_t *b,
    float *center,
    float *extent);

/** Get the first slot a cull job of a batch reads: the first instance of a range, or for a
 * listed batch the index in a slot list its slots are appended to.
 *
 * @param list The uint32_t slot list of a listed batch
 * @param packet The packet
 * @param b The batch
 * @param count Slots of the job
 * @return The first slot or list index
 */
uint32_t box_gpu_batch_slots(
    ecs_vec_t *list,
    const box_render_packet_t *packet,
    const box_render_batch_t *b,
    uint32_t count);

/** Add the cull view of the cascade of the sun of probe captures, slot 0 cascade 0.
 *
 * It draws the shadow casters among the batches of the scene with bake set that the frustum
 * of the cascade contains.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param scene Scene of the captures
 * @param view_proj World to clip space of the cascade
 */
void box_gpu_cull_capture_cascade_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    ecs_entity_t scene,
    mat4 view_proj);

/** Check whether a probe capture draws a batch.
 *
 * @param gpu The backend
 * @param b The batch
 * @param scene Scene of the captures
 * @param cascade Cascade of the cull view, -1 for a face
 * @return Whether the batch has opaque static meshes of the scene the captures draw, and for
 * the cascade casts shadows, and the backend has its mesh and storage instance buffer
 */
bool box_gpu_cull_capture_draws(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    ecs_entity_t scene,
    int32_t cascade);

/** Record the dispatches of every cull view in one compute pass.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @return Whether the pass was recorded
 */
bool box_gpu_cull_record_all(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder);

/** Record the cull dispatches of a view and its cascades that run before the view draws.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param slot Slot of the view in the view buffer
 */
void box_gpu_cull_record(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    int32_t slot);

/** Check whether the cascades of a view cull their casters by receiver masks in its late phase,
 * which box_gpu_cull_record_casters records before.
 *
 * @param gpu The backend
 * @param slot Slot of the view in the view buffer
 * @return Whether the view has receiver masks
 */
bool box_gpu_cull_masked(
    box_gpu_t *gpu,
    int32_t slot);

/** Record the receiver masks of a view from the depth its early prepass drew, which the late
 * phase culls its cascades against. Call after box_gpu_cull_record_hiz, before
 * box_gpu_cull_record_late.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param depth The depth of the view
 * @param blended Its depth with its blended surfaces, NULL for none
 * @param width Width of the depth
 * @param height Height of the depth
 * @param slot Slot of the view in the view buffer
 */
void box_gpu_cull_record_casters(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    WGPUTextureView depth,
    WGPUTextureView blended,
    uint32_t width,
    uint32_t height,
    int32_t slot);

/** Create the layouts and texture of the receiver masks.
 *
 * @param gpu The backend
 */
void box_gpu_receivers_init(
    box_gpu_t *gpu);

/** Release the buffers, texture and layouts of the receiver masks.
 *
 * @param gpu The backend
 */
void box_gpu_receivers_fini(
    box_gpu_t *gpu);

/** Forget the receiver masks of the previous target.
 *
 * @param gpu The backend
 */
void box_gpu_receivers_begin(
    box_gpu_t *gpu);

/** Add the receiver masks of a view.
 *
 * @param gpu The backend
 * @param v The view
 * @param slot Slot of the view in the view buffer
 * @param inv_view_proj Clip space of the view to world space
 * @param u Uniforms of the view, with its cascades
 * @param kept Cascades that keep their render and add casters to it
 * @param reach World units a shadow lookup of a surface reads behind it, for a diffuse
 * transmission
 * @return Index of its masks, the first word of the mask of cascade c is index *
 * BOX_GPU_RECEIVER_VIEW_WORDS + c * BOX_GPU_RECEIVER_WORDS
 */
int32_t box_gpu_receivers_add(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    int32_t slot,
    mat4 inv_view_proj,
    const box_gpu_view_uniforms_t *u,
    uint32_t kept,
    float reach);

/** Upload the receiver masks and uniforms of the target, growing the texture to hold them.
 *
 * @param gpu The backend
 */
void box_gpu_receivers_upload(
    box_gpu_t *gpu);

/** Get the depth the blended surfaces of a view draw into for its receiver masks, the size of
 * the depth of the view. The nearest of them that is in front of the depth of the view, where
 * one is, starts the stretch of the view ray that holds every surface the pixel blends.
 *
 * @param gpu The backend
 * @param width Width of the depth of the view
 * @param height Height of the depth of the view
 * @return The depth to draw the blended surfaces into
 */
WGPUTextureView box_gpu_receivers_depth(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height);

/** Record the passes that fill the masks of a view in the receivers texture.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param depth Depth of the view, NULL to fill its masks
 * @param blended Depth with its blended surfaces (box_gpu_receivers_depth), NULL for none
 * @param width Width of the depths
 * @param height Height of the depths
 * @param slot Slot of the view in the view buffer
 */
void box_gpu_receivers_record(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    WGPUTextureView depth,
    WGPUTextureView blended,
    uint32_t width,
    uint32_t height,
    int32_t slot);

/** Check whether a view culls by occlusion and draws in two phases.
 *
 * @param gpu The backend
 * @param slot Slot of the view in the view buffer
 * @return Whether the view has a late phase
 */
bool box_gpu_cull_occludes(
    box_gpu_t *gpu,
    int32_t slot);

/** Record the pyramid of a view from the depth of its early draw, which its late phase tests
 * against. Call before box_gpu_cull_record_late.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param depth The depth the early draw wrote
 * @param slot Slot of the view in the view buffer
 */
void box_gpu_cull_record_hiz(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    WGPUTextureView depth,
    int32_t slot);

/** Record the late phase of a view: the dispatches that test what the early draw left out
 * against its pyramid, which a mesh draw with a history gets in its late arguments and appended
 * to its early ones, and those of its cascades culled against receiver masks.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param slot Slot of the view in the view buffer
 */
void box_gpu_cull_record_late(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    int32_t slot);

/** Copy the counters of the views of a target for the status of their culling.
 *
 * @param gpu The backend
 * @param encoder The encoder of the target, after its views
 * @param packet The packet
 */
void box_gpu_cull_finish(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet);

/** List the draw arguments of the transmissive draws of the views that report their counts,
 * which a copy of the counters then also reads back.
 *
 * @param c The cull state
 * @param packet The packet
 * @param r The copy whose lists it fills, NULL to only count
 * @return The transmissive draws listed
 */
int32_t box_gpu_cull_glass_list(
    const box_gpu_cull_t *c,
    const box_render_packet_t *packet,
    box_gpu_cull_readback_t *r);

/** Count the transmissive instances the cull pass of each view of a mapped copy kept and keep
 * them as the last counts of the view, unless it has counts of a newer frame.
 *
 * @param c The cull state
 * @param r The copy, mapped
 * @param args The draw arguments read back
 */
void box_gpu_cull_glass_publish(
    box_gpu_cull_t *c,
    const box_gpu_cull_readback_t *r,
    const uint32_t *args);

/** Check whether the cull pass of a view kept none of its transmissive instances: the last
 * counts read back are of a frame at most BOX_GPU_CULL_GLASS_FRAMES ago, of as many transmissive
 * instances as the view tests now, and none of them was visible.
 *
 * A view whose counts are not known draws them: its first frames, after it got or lost some, or
 * when the GPU is far behind. So a transmissive surface coming into view shows as late as the
 * counts take to arrive, and a view that never shows one takes no snapshot.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param slot Slot of the view in the view buffer
 * @return Whether the view has transmissive draws and none of their instances is visible
 */
bool box_gpu_cull_glass_hidden(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    int32_t slot);

/** Create the layouts, pipelines layouts and empty bindings of the depth pyramid.
 *
 * @param gpu The backend
 */
void box_gpu_hiz_init(
    box_gpu_t *gpu);

/** Release the pyramids, histories, pipelines and layouts of the occlusion culling.
 *
 * @param gpu The backend
 */
void box_gpu_hiz_fini(
    box_gpu_t *gpu);

/** Get the pyramid of a render size, created on first use.
 *
 * @param gpu The backend
 * @param width Render width in pixels
 * @param height Render height in pixels
 * @return The pyramid
 */
box_gpu_hiz_t* box_gpu_hiz_get(
    box_gpu_t *gpu,
    int32_t width,
    int32_t height);

/** Get the pyramid a frozen view culls by: one of its own, built in the frame that captured its
 * camera and kept since, as the depth of later frames is that of another camera.
 *
 * @param gpu The backend
 * @param v The frozen view
 * @param frame Frame of the packet
 * @param width Render width in pixels
 * @param height Render height in pixels
 * @return The pyramid, NULL when the frame that captured the camera did not build it
 */
box_gpu_hiz_t* box_gpu_hiz_frozen(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    int64_t frame,
    int32_t width,
    int32_t height);

/** Get the history of a view in a target, created on first use.
 *
 * @param gpu The backend
 * @param t The target
 * @param v The view
 * @return The history
 */
box_gpu_cull_history_t* box_gpu_hiz_history(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_view_t *v);

/** Give every instance page a view draws opaque batches from a range of its history.
 *
 * When the ranges do not fit, the history starts over in a larger buffer, as if the view drew
 * every instance the previous frame.
 *
 * @param gpu The backend
 * @param h The history
 * @param packet The packet
 * @param index Index of the view in the packet
 */
void box_gpu_hiz_ranges(
    box_gpu_t *gpu,
    box_gpu_cull_history_t *h,
    const box_render_packet_t *packet,
    int32_t index);

/** Get the history words of an instance page: the history page that holds them and the first
 * word in it.
 *
 * @param h The history
 * @param buffer Handle of the instance page
 * @param offset Receives the first word, UINT32_MAX when the buffer has no range
 * @param page Receives the page, 0 when the buffer has no range
 */
void box_gpu_hiz_words_of(
    const box_gpu_cull_history_t *h,
    uint32_t buffer,
    uint32_t *offset,
    uint32_t *page);

/** Get the bind group of a history page and a pyramid, created again when either changed.
 *
 * @param gpu The backend
 * @param h The history
 * @param hiz The pyramid
 * @param page The page of the history, the first one when it has none
 * @return The bind group
 */
WGPUBindGroup box_gpu_hiz_group(
    box_gpu_t *gpu,
    box_gpu_cull_history_t *h,
    box_gpu_hiz_t *hiz,
    uint32_t page);

/** Record the reduction of a depth texture into every level of a pyramid.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param hiz The pyramid
 * @param depth The depth texture
 */
void box_gpu_hiz_build(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    box_gpu_hiz_t *hiz,
    WGPUTextureView depth);

/** Release the pyramids that no cull pass used for a while.
 *
 * @param gpu The backend
 */
void box_gpu_hiz_purge(
    box_gpu_t *gpu);

/** Release the history of a view when no cull pass used it for a while.
 *
 * @param gpu The backend
 * @param s The state of the view
 * @param all Release it whether or not it was used
 */
void box_gpu_hiz_history_purge(
    box_gpu_t *gpu,
    box_gpu_view_state_t *s,
    bool all);

/** Get the cull view of a view or of one of its cascades.
 *
 * @param gpu The backend
 * @param slot Slot of the view in the view buffer
 * @param cascade Cascade, -1 for the view itself
 * @return The cull view, NULL when the view does not draw
 */
const box_gpu_cull_view_t* box_gpu_cull_view(
    box_gpu_t *gpu,
    int32_t slot,
    int32_t cascade);

/** Record the indirect draw of a batch of a cull view.
 *
 * Binds the mesh, the instance page at group unless it is bound there already, the visible
 * slots of the draw and draws with the arguments the cull pass wrote. A draw with levels of
 * detail records an indirect draw per level instead, each with the mesh of its level.
 *
 * @param gpu The backend
 * @param pass The render pass
 * @param packet The packet
 * @param draw The draw
 * @param group Bind group index the instance page is bound at
 * @param late Draw what the late phase kept instead of the early or only phase
 * @param shading Bind the shading stream of the page too, for a pipeline with instance_layout
 * @param bound Instance bind group bound last in the pass, NULL for none, updated
 * @return Whether the draw was recorded
 */
bool box_gpu_cull_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_gpu_cull_draw_t *draw,
    uint32_t group,
    bool late,
    bool shading,
    WGPUBindGroup *bound);

/** What a pass bound for the draws of a cull view, so that a draw binds what changed */
typedef struct box_gpu_draw_state_t {
    uint32_t material_group;        /**< Bind group index of the material group */
    uint32_t instance_group;        /**< Bind group index of the instance page */
    bool late;                      /**< Draw what the late phase kept */
    WGPURenderPipeline pipeline;    /**< Pipeline bound last, NULL for none */
    WGPUBindGroup material;         /**< Material group bound last, NULL for none */
    uint32_t kind;                  /**< Dynamic offset the material group was bound with */
    WGPUBindGroup instances;        /**< Instance group bound last, NULL for none */
    uint32_t serial;                /**< Serial of the run, which draws each pool once, 0 for a
                                     *   run without pooled draws (box_gpu_draw_serial) */
} box_gpu_draw_state_t;

/** The pipeline and material group a draw binds */
typedef struct box_gpu_draw_bind_t {
    WGPURenderPipeline pipeline;    /**< The pipeline, NULL to leave the draw out */
    WGPUBindGroup material;         /**< The material group */
    uint32_t kind;                  /**< Dynamic offset of the material group */
    WGPURenderPipeline pooled;      /**< The pooled variant of the pipeline, NULL for none: the
                                     *   pools of the draw draw with it */
} box_gpu_draw_bind_t;

/** Get what a draw of a box_gpu_draw_run binds.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param b The batch of the draw
 * @param ctx The context of the run
 * @param out Receives what the draw binds
 * @return Whether the run draws the batch
 */
typedef bool (*box_gpu_draw_resolve_t)(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b,
    void *ctx,
    box_gpu_draw_bind_t *out);

/** Record the pooled draws of the levels of a draw whose pools the run has not drawn yet, with
 * the pooled pipeline of its bind (bind->pooled).
 *
 * @param gpu The backend
 * @param pass The render pass
 * @param packet The packet
 * @param state The state of the run, with its serial
 * @param draw The draw
 * @param bind What the draw binds
 * @param drawn Receives the pooled draws recorded
 * @return The levels (bit 0 for a draw without levels) its pools draw, which it leaves out
 */
uint32_t box_gpu_cull_pool_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    box_gpu_draw_state_t *state,
    const box_gpu_cull_draw_t *draw,
    const box_gpu_draw_bind_t *bind,
    int32_t *drawn);

/** Begin a draw run that draws each pool once.
 *
 * @param gpu The backend
 * @return The serial of the run (box_gpu_draw_state_t.serial)
 */
uint32_t box_gpu_draw_serial(
    box_gpu_t *gpu);

/** Forget what a pass bound, after something else was drawn in it.
 *
 * @param state The state
 */
void box_gpu_draw_state_reset(
    box_gpu_draw_state_t *state);

/** Bind the pipeline and material group of a draw where they changed and record its indirect
 * draw (box_gpu_cull_draw).
 *
 * @param gpu The backend
 * @param pass The render pass
 * @param packet The packet
 * @param state What the pass bound, updated
 * @param draw The draw
 * @param bind What the draw binds
 * @return Whether the draw was recorded
 */
bool box_gpu_draw_bound(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    box_gpu_draw_state_t *state,
    const box_gpu_cull_draw_t *draw,
    const box_gpu_draw_bind_t *bind);

/** Record the draws of a cull view that a resolve function keeps, in order.
 *
 * @param gpu The backend
 * @param pass The render pass
 * @param packet The packet
 * @param cv The cull view, NULL for none
 * @param state What the pass bound, updated
 * @param resolve Picks the draws and what they bind
 * @param ctx Context passed to resolve
 * @return Draws recorded
 */
int32_t box_gpu_draw_run(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_gpu_cull_view_t *cv,
    box_gpu_draw_state_t *state,
    box_gpu_draw_resolve_t resolve,
    void *ctx);

/** Make the arguments of the wire draws of a cull view: per draw of the view the arguments of
 * its early or only phase with firstIndex and baseVertex 0, its instance count copied from the
 * arguments the cull pass wrote in the encoder. The copies are recorded before the pass that
 * draws the wires.
 *
 * @param gpu The backend
 * @param encoder The encoder of the target, after its cull pass
 * @param cv The cull view
 * @return The arguments, BOX_GPU_INDIRECT_ARGS words per draw of the view, which the caller
 * releases; NULL for a view without draws
 */
WGPUBuffer box_gpu_cull_wire_args(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_gpu_cull_view_t *cv);

/** Record the wire draw of a batch of a cull view (debug_wire.wgsl): the indirect draw of
 * box_gpu_cull_draw with its wire arguments (box_gpu_cull_wire_args), the shared sequence 0, 1,
 * 2, ... as the index buffer and the visible entries at vertex slot 0; the shader loads index and
 * vertex itself.
 *
 * firstIndex and baseVertex of the wire arguments are 0, so vertex_index runs 0 to index_count -
 * 1. Binds the depth only instance group at group, the caller the mesh group. Every kept instance
 * draws with the batch mesh at level 0, also for a draw with levels of detail.
 *
 * @param gpu The backend
 * @param pass The render pass
 * @param packet The packet
 * @param draw The draw
 * @param group Bind group index the instance page is bound at
 * @param args The wire arguments of the cull view of the draw
 * @param record Index of the draw in its cull view, its record in args
 * @param sequence Index buffer of the sequence, at least index_count of the mesh long
 * @param shading Bind the shading stream and material table of the page too, for the wire
 * pipeline of the batches with a WindSway (material_instance_layout)
 * @param bound Instance bind group bound last in the pass, NULL for none, updated
 * @return Whether the draw was recorded
 */
bool box_gpu_cull_draw_wire(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_gpu_cull_draw_t *draw,
    uint32_t group,
    WGPUBuffer args,
    uint32_t record,
    WGPUBuffer sequence,
    bool shading,
    WGPUBindGroup *bound);

/** Read back what the frustums of the cull pass of a view kept in the last rendered target,
 * waiting for the copy. Only call this on the thread that renders.
 *
 * @param gpu The backend, NULL for none
 * @param view Entity with the View
 * @param cascade The one frustum to read, -1 for the view; ignored when all is set
 * @param all Read every frustum of the view, the view itself in tested and visible and the
 * cascades in the casters counts, instead of one frustum in tested and visible
 * @param out Receives the counts
 * @return Whether the last rendered target culled the frustums
 */
bool box_gpu_cull_stats_read(
    box_gpu_t *gpu,
    ecs_entity_t view,
    int32_t cascade,
    bool all,
    box_render_cull_stats_t *out);

#endif

#endif
