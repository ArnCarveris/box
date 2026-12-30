/**
 * @file render/gpu_types.h
 * @brief Constants and state types of the webgpu backend.
 *
 * Included by gpu.h, which declares the functions of the backend sources.
 */

#ifndef BOX_RENDER_GPU_TYPES_H
#define BOX_RENDER_GPU_TYPES_H

#include "render.h"
#include "shadows.h"
#include "packet_light.h"
#include "packet_terrain.h"
#include "packet_texture_graph.h"

#ifdef BOX_RENDER_WGPU

#ifdef __EMSCRIPTEN__
#include <webgpu/webgpu.h>
#else
#include <webgpu.h>
#include <wgpu.h>
#endif

/** Color format of offscreen targets */
#define BOX_GPU_OFFSCREEN_FORMAT (WGPUTextureFormat_RGBA8UnormSrgb)

/** Color formats the particle and grass draw pipelines are created for, at most */
#define BOX_GPU_BLIT_FORMATS (8)

/** Format of sampled textures, which albedo and emissive layers read through an sRGB view */
#define BOX_GPU_TEXTURE_FORMAT (WGPUTextureFormat_RGBA8Unorm)

/** Format of the view of a texture that decodes display encoded colors */
#define BOX_GPU_TEXTURE_SRGB (WGPUTextureFormat_RGBA8UnormSrgb)

/** Format of single channel sampled textures, which every layer reads as stored */
#define BOX_GPU_TEXTURE_SINGLE (WGPUTextureFormat_R8Unorm)

/** First shader handle of the stages the backend generates for the texture graphs, above the
 * handles the main thread gives */
#define BOX_GPU_TEXTURE_GRAPH_SHADER_FIRST (0x70000000u)

/** TextureWrap modes the samplers are created for */
#define BOX_GPU_WRAPS (3)

/** Anisotropy levels the samplers are created for: 1, 2, 4, 8 and 16 samples */
#define BOX_GPU_ANISOTROPY_LEVELS (5)

/** Bytes a row of a texture to buffer copy is aligned to */
#define BOX_GPU_ROW_ALIGN (256)

/** Bytes of the grid of a sampled terrain without cells */
#define BOX_GPU_TERRAIN_SAMPLE_EMPTY (16u)

/** Depth format of the views, cleared to 0 and compared with greater for reversed Z. Its
 * stencil holds the portal regions of a view (BOX_RENDER_STENCIL_REGION). Views of it that
 * are sampled take the depth aspect only (box_gpu_depth_sample_view) */
#define BOX_GPU_DEPTH_FORMAT (WGPUTextureFormat_Depth32FloatStencil8)

/** Bytes between the uniforms of two views, a multiple of the dynamic offset alignment */
#define BOX_GPU_VIEW_STRIDE (1536)

/** Windows of the baked cookie of clouds a view reads at most, finest first (gpu_cookie.c) */
#define BOX_GPU_COOKIE_LEVELS (4)

/** Sampled textures per shader stage of the WebGPU default limits, which the device raises to
 * what the adapter offers */
#define BOX_GPU_SAMPLED_TEXTURES (16u)

/** Uniform buffers per shader stage of the WebGPU default limits, all that some browsers
 * offer: box_gpu_pipeline_layout_create checks every layout against it */
#define BOX_GPU_UNIFORM_BUFFERS (12u)

/** Storage buffers per shader stage of the WebGPU default limits, which the device raises to
 * what the adapter offers: the fragment stage of the forward pass binds 11 with a sector grid */
#define BOX_GPU_STORAGE_BUFFERS (8u)

/** Storage buffers the fragment stage of the forward pass binds */
#define BOX_GPU_FORWARD_STORAGE (11u)

/** Color format of the HDR target a view with effects renders into */
#define BOX_GPU_HDR_FORMAT (WGPUTextureFormat_RGBA16Float)

/** Effect passes, HDR targets and the state effects keep across frames */
typedef struct box_gpu_effects_t box_gpu_effects_t;

/** Pipelines of the ambient occlusion (Gtao) and its images per target and view */
typedef struct box_gpu_gtao_t box_gpu_gtao_t;

/** Ground maps of the scenes and their pipeline (gpu_ground.c) */
typedef struct box_gpu_ground_t box_gpu_ground_t;

/** Pipelines and white fallback of the opaque snapshot of transmission */
typedef struct box_gpu_transmission_t box_gpu_transmission_t;

/** Pipelines and vertices of the portal marks of the views (gpu_portal_stencil.h) */
typedef struct box_gpu_portal_stencil_t box_gpu_portal_stencil_t;

/** Opaque snapshot of a target that transmissive draws sample, with its blur pyramid */
typedef struct box_gpu_snapshot_t box_gpu_snapshot_t;

/** Textures, pipelines and timing of the probe captures */
typedef struct box_gpu_bake_t box_gpu_bake_t;

/** LUTs, pipelines and timing of the atmosphere passes */
typedef struct box_gpu_atmos_t box_gpu_atmos_t;

/** Pipelines and frame buffers of the particle passes */
typedef struct box_gpu_particles_t box_gpu_particles_t;

/** Pipelines, textures and frame buffers of the fields of WaterRipples */
typedef struct box_gpu_ripples_t box_gpu_ripples_t;

/** Pipelines, buffers and texture arrays of the spectra of WaterSpectrum */
typedef struct box_gpu_spectra_t box_gpu_spectra_t;

/** Pipelines and the buffer of the draws of the fog volumes */
typedef struct box_gpu_fog_volumes_t box_gpu_fog_volumes_t;

/** Pipelines and the buffer of the draws of the star fields */
typedef struct box_gpu_star_fields_t box_gpu_star_fields_t;

/** Pipelines of the background draws of the height fogs */
typedef struct box_gpu_height_fogs_t box_gpu_height_fogs_t;

/** Pipelines and the buffer of the draws of the planet atmosphere shells */
typedef struct box_gpu_planets_t box_gpu_planets_t;

/** Pipelines and the uniform buffer of the debug passes of the views */
typedef struct box_gpu_debug_t box_gpu_debug_t;

/** Masks, pipelines and buffers of the outlines of the views (gpu_outline.c) */
typedef struct box_gpu_outline_t box_gpu_outline_t;

/** Frozen cameras of the debug passes (gpu_debug_frustum.c) */
/** Images of the planar reflections of the views, per target, view and plane slot */
typedef struct box_gpu_planar_t box_gpu_planar_t;

/** A capture on its way from the GPU to its PNG file */
typedef struct box_gpu_capture_t box_gpu_capture_t;

/** Thread that writes the PNG files of the captures (capture.c) */
typedef struct box_gpu_capture_writer_t box_gpu_capture_writer_t;

/** A render or compute pipeline of the pipeline cache, which owns it (gpu_pipeline.c) */
typedef struct box_gpu_pipeline_t box_gpu_pipeline_t;

/** The bind group layouts of pipelines whose pipeline layout follows from their shader
 * (gpu_layout.h) */
typedef struct box_gpu_layout_t box_gpu_layout_t;

/** The layouts of the backend and its groups of reducible layouts (gpu_layout.c) */
typedef struct box_gpu_layouts_t box_gpu_layouts_t;

/** Most compute pipelines of a box_gpu_compute_set_t */
#define BOX_GPU_COMPUTE_SET_MAX (11)

/** The pipeline layout and entry point of a compute pipeline of a set */
typedef struct box_gpu_compute_entry_t {
    WGPUPipelineLayout layout;      /**< Pipeline layout, NULL with groups */
    const char *entry;              /**< Entry point in the module of the shader of the set */
    const box_gpu_layout_t *groups; /**< Layouts the pipeline layout follows from, NULL for
                                     *   layout */
    const WGPUConstantEntry *constants; /**< Override constants of the entry point, NULL for
                                     *   none */
    uint32_t constant_count;        /**< Override constants of the entry point */
} box_gpu_compute_entry_t;

/** The compute pipelines of entry points of one shader, made again when the shader is
 * recompiled (box_gpu_compute_set_update). It holds their entries in the pipeline cache. */
typedef struct box_gpu_compute_set_t {
    box_gpu_pipeline_t *current[BOX_GPU_COMPUTE_SET_MAX]; /**< Held entry of each pipeline,
                                     *   created, NULL until the first ones exist */
    box_gpu_pipeline_t *next[BOX_GPU_COMPUTE_SET_MAX]; /**< Held entries of the pipelines of
                                     *   the requested revision while they are created, else
                                     *   NULL */
    int32_t revision;               /**< Revision of the shader of the current pipelines */
    int32_t requested;              /**< Revision of the shader of the last request */
} box_gpu_compute_set_t;

/** A render pipeline of a shader, made again when the shader is recompiled
 * (box_gpu_render_stage). It holds its entry in the pipeline cache. */
typedef struct box_gpu_render_stage_t {
    box_gpu_pipeline_t *current;    /**< Held entry of the pipeline, created, NULL until the
                                     *   first one exists */
    box_gpu_pipeline_t *next;       /**< Held entry of the pipeline of the requested revision
                                     *   while it is created, else NULL */
    int32_t requested;              /**< Revision of the shader of the last request */
} box_gpu_render_stage_t;

/** The render pipelines of variants and color formats of a shader */
typedef struct box_gpu_pipeline_set_t {
    ecs_map_t stages;               /**< Variant << 32 | format to box_gpu_render_stage_t */
} box_gpu_pipeline_set_t;

/** A render pipeline that draws into one color target, a depth target or both */
typedef struct box_gpu_pass_desc_t {
    uint32_t shader;                /**< Handle of the shader */
    WGPUPipelineLayout layout;      /**< Pipeline layout, NULL with groups */
    const box_gpu_layout_t *groups; /**< Layouts the pipeline layout follows from, NULL for
                                     *   layout */
    const char *vertex;             /**< Vertex entry point, NULL for vs */
    const char *fragment;           /**< Fragment entry point, NULL for fs, or for no fragment
                                     *   stage without a color target */
    WGPUTextureFormat format;       /**< Format of the color target, Undefined for none */
    const WGPUBlendState *blend;    /**< Blend of the color target, NULL to replace it */
    WGPUCompareFunction depth;      /**< Test against the depth target, Undefined without one */
    WGPUTextureFormat depth_format; /**< Format of the depth target, Undefined for
                                     *   BOX_GPU_DEPTH_FORMAT */
    bool depth_write;               /**< Whether it writes the depth target */
    WGPUCullMode cull;              /**< Faces culled */
    WGPUPrimitiveTopology topology; /**< Primitives, Undefined for a triangle list */
    int32_t depth_bias;             /**< Constant depth bias, in the smallest depth steps */
    float depth_slope;              /**< Slope scaled depth bias */
    const WGPUVertexBufferLayout *buffers; /**< Vertex buffers, NULL for none */
    size_t buffer_count;            /**< Vertex buffers */
    const WGPUConstantEntry *constants; /**< Constants of the fragment stage, NULL for none */
    size_t constant_count;          /**< Constants of the fragment stage */
    bool portal;                    /**< Draw only where the stencil holds the portal region of
                                     *   the reference (box_gpu_portal_stencil_face) */
} box_gpu_pass_desc_t;

/** A fullscreen triangle drawn into one color target (box_gpu_fullscreen_pass) */
typedef struct box_gpu_fullscreen_t {
    const struct box_gpu_fullscreen_t *next; /**< Next draw in the same pass */
    bool dynamic;               /**< Whether to use a dynamic binding offset */
    uint32_t offset;            /**< Dynamic binding offset in bytes */
    WGPURenderPipeline overlay; /**< Pipeline for the optional overlay */
    uint32_t quads;             /**< Number of quads for a tiled draw */
    WGPUTextureView view;           /**< The color target */
    WGPULoadOp load;                /**< What happens to the target first, Clear clears it to 0 */
    WGPURenderPipeline pipeline;    /**< The pipeline */
    WGPUBindGroup group;            /**< Bind group 0 */
    const WGPUColor *constant;      /**< Blend constant, NULL for none */
    const char *label;              /**< Label of the pass, a string that outlives the backend */
} box_gpu_fullscreen_t;

/** Alignment of the offsets of the rings, which uniform and storage bindings accept */
#define BOX_GPU_RING_ALIGN (256)

/** A uniform or storage buffer that the draws of a packet take their data from in order, from
 * offset 0 each packet (box_gpu_ring_reserve) */
typedef struct box_gpu_ring_t {
    WGPUBuffer buffer;              /**< The buffer, NULL before the first draw */
    uint64_t size;                  /**< Bytes of the buffer */
    uint64_t used;                  /**< Bytes the draws of the packet took */
} box_gpu_ring_t;

/** A bind group kept across packets, made again when its layout or one of its entries changes */
typedef struct box_gpu_group_t {
    WGPUBindGroup group;            /**< The group, NULL before the first get */
    WGPUBindGroupLayout layout;     /**< Layout of the group, referenced */
    WGPUBindGroupEntry *entries;    /**< Entries of the group, referencing the bound objects so
                                     *   that a released handle is not reused under it */
    int32_t count;                  /**< Entries */
    struct box_gpu_t *gpu;          /**< Backend that binds subsets of the group, NULL for
                                     *   none */
} box_gpu_group_t;

/** A bind group of a cache of groups found by their layout and entries (box_gpu_group_find) */
typedef struct box_gpu_cached_group_t {
    box_gpu_group_t group;          /**< The group */
    int64_t frame;                  /**< Frame of the last packet that used it */
} box_gpu_cached_group_t;

/** Backend state of a view a target renders, kept across packets */
typedef struct box_gpu_view_state_t {
    ecs_entity_t view;              /**< The view */
    int64_t stamp;                  /**< Cull pass the target last rendered the view in */
    box_gpu_group_t group;          /**< View group of its passes (view_layout) */
    box_gpu_group_t planar_group;   /**< View group of its planar reflection passes */
    box_gpu_group_t cluster_group;  /**< Group of its light cluster pass (cluster_layout) */
    struct box_gpu_cluster_t *cluster; /**< Light index list of its cluster pass, NULL until
                                     *   the view is lit by point or spot lights or probes */
    struct box_gpu_cull_history_t *history; /**< Visibility history of its occlusion culling,
                                     *   NULL until it culls against a depth pyramid */
    struct box_gpu_froxels_t *froxels; /**< Froxel grid of its fog volumes, NULL until it draws
                                     *   fog volumes */
    struct box_gpu_gtao_view_t *gtao; /**< Ambient occlusion images, NULL until it applies Gtao */
    ecs_vec_t effects;              /**< box_gpu_fx_state_t* of the effects of its chain */
} box_gpu_view_state_t;

/** A surface on the GPU: the image it presents and the image views render into */
typedef struct box_gpu_target_t {
    uint32_t handle;                /**< Handle the main thread assigned */
    bool kept;                      /**< Its last packet kept its image (box_render_target_t.keep),
                                     *   so the state of its views and their histories stay */
    box_render_target_desc_t desc;  /**< Size and kind of the target */
    WGPUSurface surface;            /**< Surface of a window, NULL for an offscreen target */
    WGPUTextureFormat format;       /**< Color format of the presented image */
    WGPUTextureUsage usage;         /**< Usage of the presented image */
    WGPUTexture output;             /**< Texture of an offscreen target, NULL for a window */
    WGPUTextureView output_view;    /**< View materials sample the output of a texture target */
    WGPUTexture scene;              /**< Render size texture, NULL when it equals the output */
    WGPUTextureView scene_view;     /**< View of the scene texture */
    WGPUBindGroup blit_group;       /**< Binds the scene texture to the blit pipeline */
    WGPUTexture depth;              /**< Depth texture of the views at the render size */
    WGPUTextureView depth_view;     /**< View of the depth aspect, which shaders sample */
    WGPUTextureView depth_attachment; /**< View of depth and stencil the passes render into */
    bool immediate;                /**< The window can present without vertical sync */
    WGPUBuffer readback;            /**< Idle buffer the next capture copies the image into */
    uint64_t readback_size;         /**< Bytes of the idle readback buffer */
    box_gpu_capture_t *capture;     /**< Copy recorded in this frame, not yet mapped */
    box_gpu_snapshot_t *snapshot;   /**< Opaque snapshot of its views, NULL until a view draws a
                                     *   transmissive shape */
    ecs_vec_t views;                /**< box_gpu_view_state_t* of the views it renders */
    struct box_gpu_fx_target_t *effects; /**< HDR images of the effect chains of its views,
                                     *   NULL until a view runs effects */
} box_gpu_target_t;

/** A compiled shader module */
typedef struct box_gpu_shader_t {
    WGPUShaderModule module;        /**< The module */
    int32_t revision;               /**< Times the module was compiled under its handle */
} box_gpu_shader_t;

/** Vertex and index buffers of a mesh.
 *
 * A mesh page holds surface assets, vertices, per-vertex data and indices. Draws share its
 * buffers and instance group. The cull pass writes firstIndex, baseVertex and asset_base for
 * each visible slot. */
typedef struct box_gpu_mesh_t {
    WGPUBuffer surface_assets;      /**< Buffer the shaders read the surface assets from: the
                                     *   page buffer, or the buffer of the mesh (own_assets) */
    uint64_t surface_asset_size;    /**< Bytes of the surface assets, one zero vec4 without any */
    uint32_t asset_base;            /**< First vec4 of the surface assets in surface_assets */
    bool own_assets;                /**< surface_assets is a buffer of the mesh, released with
                                     *   it: the heights of a grid mesh of terrain tiles */
    bool assets;                    /**< The mesh has surface assets */
    uint32_t header;                /**< vec4 of the page a pooled draw finds the mesh by: first
                                     *   vertex, data (0xFFFFFFFF for none) and index vec4 and
                                     *   index count (pool_vertex.wgsl); 0 without one */
    WGPUBuffer buffer;              /**< Mesh pool page buffer with the vertices and indices */
    int32_t page;                   /**< Page of the mesh pool */
    uint64_t range;                 /**< Offset of its range in the page buffer */
    uint64_t offset;                /**< Offset of the vertices in the page buffer */
    uint64_t vertex_bind;           /**< Offset its draws bind the page at as the vertex stream:
                                     *   0, or offset for a mesh with per vertex data, whose data
                                     *   stream its baseVertex can not index */
    uint32_t base_vertex;           /**< baseVertex of its draws: its first vertex in the page
                                     *   bound at vertex_bind */
    uint32_t first_index;           /**< firstIndex of its draws: its first index in the page */
    uint64_t alloc_size;            /**< Bytes allocated from the page */
    uint64_t vertex_size;           /**< Bytes of the vertices */
    uint64_t index_offset;          /**< Offset of the indices in the page buffer */
    uint64_t index_size;            /**< Bytes of the indices */
    uint64_t data_offset;           /**< Offset of the per vertex data stream in the page
                                     *   buffer, two vec4 per vertex, after the vertices */
    uint64_t data_size;             /**< Bytes of the per vertex data stream, 0 for a mesh
                                     *   without data, whose draws bind no data stream */
    uint64_t id;                    /**< Id unique to this mesh, unlike its reusable handle */
    uint32_t index_count;           /**< Indices to draw */
    WGPUBindGroup wire;             /**< Vertices and indices as the storage buffers of a wire
                                     *   draw (debug_wire.wgsl), NULL until the first one */
    WGPUBindGroup wire_data;        /**< wire with the per vertex data, of the wire draws of
                                     *   vs_wind_data, NULL until the first one or without data */
    WGPUBuffer adjacency;       /**< Indices then adjacent vertices as uint32_t arrays, NULL
                                 *   until a wire draw or if unsupported */
    bool wireable;                  /**< The vertices and the adjacency fit in a storage buffer
                                     *   binding, so the mesh can be wired */
    bool wire_reported;             /**< The error of a mesh that is not wireable was logged */
    float center[3];                /**< Center of the box around the vertex positions */
    float extent[3];                /**< Half size of the box around the vertex positions */
    struct box_gpu_terrain_mesh_t *terrain; /**< Slots and atlases of a grid mesh of terrain
                                     *   tiles, NULL for other meshes (gpu_terrain.h) */
} box_gpu_mesh_t;

/** A visible entry of a mesh draw, its vertex stream at slot 1: the slot of an instance with the
 * surface asset base and baseVertex of the mesh of the draw and the owner code of its batch,
 * which the cull pass copies from the arguments of the draw (BOX_GPU_DRAW_ARGS) */
typedef struct box_gpu_visible_t {
    uint32_t slot;                  /**< Page slot of the instance, with its dither code */
    uint32_t asset_base;            /**< box_gpu_mesh_t.asset_base */
    uint32_t base_vertex;           /**< box_gpu_mesh_t.base_vertex */
    uint32_t owner;                 /**< Owner code of the batch (box_render_batch_t.sector), whose
                                     *   single sector shades its fragments (sector_fragment) */
} box_gpu_visible_t;

/** Frames the CPU may submit before it waits for the GPU to finish the oldest */
#define BOX_GPU_FRAMES_IN_FLIGHT (2)

/** A free range of a page of the mesh pool */
typedef struct box_gpu_mesh_range_t {
    uint64_t offset;                /**< Offset of the range in the page buffer */
    uint64_t size;                  /**< Bytes of the range */
} box_gpu_mesh_range_t;

/** A buffer of the mesh pool that meshes take ranges of */
typedef struct box_gpu_mesh_page_t {
    WGPUBuffer buffer;              /**< The buffer, NULL when it could not be created */
    uint64_t size;                  /**< Bytes of the buffer */
    ecs_vec_t free;                 /**< box_gpu_mesh_range_t, the free ranges by offset */
} box_gpu_mesh_page_t;

/** A sampler of the backend with the state it was created with */
typedef struct box_gpu_sampler_t {
    WGPUAddressMode address[3];     /**< Address modes along u, v and w */
    WGPUFilterMode mag;             /**< Magnification filter */
    WGPUFilterMode min;             /**< Minification filter */
    WGPUMipmapFilterMode mip;       /**< Filter between mip levels */
    float lod_min;                  /**< Lowest level of detail */
    float lod_max;                  /**< Highest level of detail */
    WGPUCompareFunction compare;    /**< Comparison of a comparison sampler */
    uint32_t anisotropy;            /**< Maximum anisotropic samples */
    WGPUSampler sampler;            /**< The sampler */
} box_gpu_sampler_t;

/** A texture of one texel per layer, bound where a feature has no texture of its own */
typedef struct box_gpu_placeholder_t {
    WGPUTextureFormat format;       /**< Format of the texture */
    WGPUTextureViewDimension dimension; /**< Dimension of the view, 2D when undefined */
    WGPUTextureUsage usage;         /**< Usage besides TextureBinding, such as StorageBinding */
    uint32_t layers;                /**< Array layers, 1 when 0 */
    uint32_t size;                  /**< Bytes of the texel, 0 for a texel of zeros */
    union {                         /**< Value of every texel, size bytes of it */
        uint8_t u8[16];             /**< As bytes */
        uint16_t u16[8];            /**< As 16 bit channels, such as halfs */
        uint32_t u32[4];            /**< As 32 bit unsigned channels */
        float f32[4];               /**< As 32 bit float channels */
    } texel;
} box_gpu_placeholder_t;

/** A placeholder texture of the backend with the description it was created for */
typedef struct box_gpu_placeholder_entry_t {
    box_gpu_placeholder_t desc;     /**< Its description */
    WGPUTexture texture;            /**< The texture */
    WGPUTextureView view;           /**< Its view */
} box_gpu_placeholder_entry_t;

/** Color space the mip levels of a texture are averaged in */
typedef enum box_gpu_mip_space_t {
    BOX_GPU_MIP_UNKNOWN,            /**< No layer bound the texture yet */
    BOX_GPU_MIP_LINEAR,             /**< As stored, for the ORM, normal and distance layers */
    BOX_GPU_MIP_SRGB                /**< In linear light through the sRGB view, for the color
                                     *   layers */
} box_gpu_mip_space_t;

/** The views and groups that make the mip levels of a texture, each from the level above it, in
 * one format: blit groups of render passes, or the groups of the mip dispatches of blit.wgsl that
 * store the levels of an RGBA8Unorm texture with storage usage */
typedef struct box_gpu_mip_chain_t {
    WGPUTextureFormat format;       /**< Format of the views */
    uint32_t levels;                /**< Levels of the texture */
    bool stored;                    /**< The groups are those of the mip dispatches */
    WGPUTextureView *views;         /**< View of each level */
    WGPUBindGroup *groups;          /**< Group that samples each level, but the last, and with
                                     *   stored writes the next */
} box_gpu_mip_chain_t;

/** A page of small textures of one size, format, mip count and usage: a 2D array texture whose
 * layers hold them, so they do not each add a texture to the device */
typedef struct box_gpu_texture_page_t {
    WGPUTexture texture;            /**< The array texture */
    WGPUTextureUsage usage;         /**< Usage of the array texture */
    WGPUTextureFormat format;       /**< Format of its layers */
    uint32_t width;                 /**< Width of the first level */
    uint32_t height;                /**< Height of the first level */
    uint32_t mips;                  /**< Mip levels */
    uint32_t layers;                /**< Layers it holds */
    uint32_t used;                  /**< Layers in use */
    bool *taken;                    /**< Whether each layer is in use */
} box_gpu_texture_page_t;

/** A sampled texture with its mip chain and the two views the layers bind */
typedef struct box_gpu_texture_t {
    WGPUTexture texture;            /**< The texture, the array texture of its page for a layer */
    box_gpu_texture_page_t *page;   /**< Page whose layer it is, NULL for a texture of its own */
    uint32_t layer;                 /**< Its layer in the page, 0 for a texture of its own */
    WGPUTextureView linear;         /**< View of every mip level as stored */
    WGPUTextureView srgb;           /**< View of every mip level decoded from sRGB, as stored
                                     *   for a format without an sRGB variant */
    WGPUTextureView layered;        /**< View of every mip level as stored, as an array of its
                                     *   one layer, NULL until a light cookie reads it */
    WGPUTextureFormat format;       /**< Format of the texture, BOX_GPU_TEXTURE_FORMAT or
                                     *   BOX_GPU_TEXTURE_SINGLE for an uploaded image */
    uint32_t width;                 /**< Width of the first level */
    uint32_t height;                /**< Height of the first level */
    uint32_t mips;                  /**< Mip levels of the texture */
    uint32_t serial;                /**< Serial of the image it holds, unique across textures
                                     *   and changed by every write, which the consumers of its
                                     *   pixels compare */
    uint32_t generation;            /**< Generation of the texture object, unique across
                                     *   textures, which the bind groups compare */
    box_gpu_mip_space_t space;      /**< Space of the generated levels or of the layer that
                                     *   binds it */
    bool mipped;                    /**< The levels below the first were generated */
    bool single;                    /**< BOX_GPU_TEXTURE_SINGLE, whose levels average stored
                                     *   values */
    bool output;                    /**< The output of a texture graph (box_gpu_texture_output),
                                     *   not an uploaded image */
    box_gpu_mip_chain_t *chain;     /**< Views and groups of its levels, kept for an output,
                                     *   whose levels are rendered again after every write */
} box_gpu_texture_t;

/** Textures of the key of a material group: the layers, then the foam texture of a water batch
 * and the height map of a parallax batch */
#define BOX_GPU_MATERIAL_TEXTURES (BOX_RENDER_TEXTURE_SLOTS + 2)

/** Slices a texture array of the blends and layers holds at most: the materials of a palette,
 * or the heights of the kinds of a TileTerrain followed by the maps of the layers of a
 * TextureLayers */
#define BOX_GPU_ARRAY_SLICES (64)

_Static_assert(BOX_RENDER_BLEND_SLICES <= BOX_GPU_ARRAY_SLICES, "a palette fits an array");
_Static_assert(BOX_TILE_TERRAIN_KINDS + BOX_RENDER_LAYERS * BOX_RENDER_LAYER_MAPS <=
    BOX_GPU_ARRAY_SLICES, "the kinds of a TileTerrain and the layer maps fit an array");

/** Map of a texture array of the layers of a TextureLayers, the maps of each layer (and the
 * heights of a TextureBlend before them) as stored, a slice default of white or a flat normal */
#define BOX_GPU_LAYER_MAP (BOX_RENDER_BLEND_SOURCES)

/** Map of a texture array of a palette: the ORM of each material with its height in alpha */
#define BOX_GPU_PALETTE_ORMH (BOX_RENDER_BLEND_SOURCES + 1)

/** Map of a texture array of a palette: x and y of the tangent space normal of each material
 * in two channels */
#define BOX_GPU_PALETTE_NORMAL (BOX_RENDER_BLEND_SOURCES + 2)

/** What a texture array of the blends and layers is made of, which the arrays are looked up
 * by. Zeroed before it is filled, so it compares as bytes */
typedef struct box_gpu_blend_array_key_t {
    uint32_t map;                   /**< BOX_RENDER_BLEND_ALBEDO, _ORM, _NORMAL, _HEIGHT or
                                     *   BOX_GPU_LAYER_MAP */
    uint32_t count;                 /**< Slices */
    uint32_t quality;               /**< Largest dimension of a slice */
    uint64_t flat;                  /**< Slices whose default is a flat normal, bit per slice,
                                     *   else white */
    uint32_t sources[BOX_GPU_ARRAY_SLICES]; /**< Texture handle of each slice, 0 for the
                                     *   default of the slice */
    uint32_t heights[BOX_GPU_ARRAY_SLICES]; /**< Texture handle of the height of each slice of
                                     *   BOX_GPU_PALETTE_ORMH, 0 for none, else 0 */
    uint32_t palette;               /**< 1 for an array of a palette, else 0 */
    uint32_t codec;                 /**< box_render_texture_codec_t the slices are compressed
                                     *   with, BC or ASTC, else uncompressed */
} box_gpu_blend_array_key_t;

/** A texture array of one map of the layers of TextureBlend batches, a slice per layer, shared
 * by every blend with the same sources; or of the maps of the layers of TextureLayers batches */
typedef struct box_gpu_blend_array_t {
    box_gpu_blend_array_key_t key;  /**< What it is made of */
    uint64_t hash;                  /**< Hash of key */
    uint32_t serials[BOX_GPU_ARRAY_SLICES]; /**< Serial of the image of each source it was
                                     *   built from, 0 for none: another serial rebuilds it */
    uint32_t height_serials[BOX_GPU_ARRAY_SLICES]; /**< Serial of the image of each height
                                     *   it was built from, 0 for none */
    uint32_t version;               /**< Builds of the array, which the bind groups compare */
    WGPUTexture texture;            /**< The array, BOX_GPU_TEXTURE_FORMAT, the format of
                                     *   box_gpu_palette_format for a compressed palette */
    WGPUTextureView view;           /**< 2D array view of every level, decoded from sRGB for the
                                     *   albedo */
    uint64_t bytes;                 /**< Bytes of the array with its mip levels */
    int32_t refs;                   /**< Bind groups that bind it */
    int64_t used;                   /**< Frame of the last packet that drew with it */
    struct box_gpu_blend_array_t *next; /**< Next array with the same hash */
} box_gpu_blend_array_t;

/** Bind group of the texture_blend variant of the mesh pipeline of a binding: the arrays of the
 * layers, the mask, the emissive layer, the sampler and the uniforms of the layers. The heights
 * array is only made with a contrast above 0, else the group binds blend_flat_heights */
typedef struct box_gpu_blend_group_t {
    box_render_texture_blend_t blend; /**< The blend it was bound with */
    uint32_t emissive;              /**< Texture handle of the emissive layer it was bound with,
                                     *   0 for none */
    uint32_t wrap;                  /**< TextureWrap of the sampler it was bound with */
    uint32_t anisotropy;            /**< Anisotropic samples of that sampler */
    box_gpu_blend_array_t *arrays[BOX_RENDER_BLEND_SOURCES]; /**< Its arrays, referenced, the
                                     *   heights NULL with a contrast of 0 */
    uint32_t versions[BOX_RENDER_BLEND_SOURCES]; /**< Versions of the arrays it binds */
    uint32_t mask_generation;       /**< Generation of the mask it binds */
    uint32_t emissive_generation;   /**< Generation of the emissive layer it binds */
    uint32_t bake_serial;           /**< Version of the field atlas of a terrain blend it
                                     *   binds */
    struct box_gpu_terrain_cache_t *cache; /**< Material cache of a terrain blend, NULL until
                                     *   a view draws its tiles */
    uint32_t cache_version;         /**< Version of the cache it binds */
    box_render_grass_far_t grass[BOX_RENDER_GRASS_FAR_MAX]; /**< Far fields of the Grasses on
                                     *   a terrain blend its uniforms hold, zero past the last */
    uint32_t shares[BOX_RENDER_BLEND_SLICES]; /**< Shares of the density of those Grasses on
                                     *   each slice of the palette, unorm8 each, which the
                                     *   material records of its uniforms hold */
    WGPUBuffer uniforms;            /**< BlendUniforms of mesh.wgsl */
    WGPUBindGroup group;            /**< The bind group, NULL until made */
    int64_t checked;                /**< Frame its arrays and images were last checked */
    int64_t bound;                  /**< Serial of the last making of its bind group, which
                                     *   the layers groups that extend it compare */
    uint32_t seen_textures;         /**< Texture generation of the backend when its arrays and
                                     *   images were last compared and found current, 0 for
                                     *   never */
    uint32_t seen_meshes;           /**< Mesh serial of the backend at that check */
} box_gpu_blend_group_t;

/** Bind group of the layers variant of the mesh pipelines of a binding: the entries of its
 * material or blend group, the texture array of the layer maps and the values of the layers */
typedef struct box_gpu_layer_group_t {
    uint32_t textures[BOX_GPU_MATERIAL_TEXTURES]; /**< Texture handles of the plain variant it
                                     *   was bound with, those of the target it was bound
                                     *   for replaced by 0 */
    uint32_t anisotropy;            /**< Anisotropic samples of the sampler it was bound with */
    box_gpu_blend_array_t *array;   /**< Array of the layer maps (after the heights of a blend),
                                     *   referenced */
    uint32_t version;               /**< Version of the array it binds */
    int64_t base;                   /**< Frame the blend group whose entries it binds was
                                     *   bound (box_gpu_blend_group_t.bound), 0 for the plain
                                     *   variant */
    uint32_t generations[BOX_GPU_MATERIAL_TEXTURES]; /**< Generations of the textures of the
                                     *   plain variant it binds */
    WGPUBindGroup group;            /**< The bind group, NULL until made */
    int64_t checked;                /**< Frame it was last checked */
    uint32_t seen_textures;         /**< Texture generation of the backend when its array and
                                     *   images were last compared and found current, 0 for
                                     *   never */
} box_gpu_layer_group_t;

/** A BOX_RENDER_BINDING: what the batches with its handle bind, and the bind groups of it made
 * on first use */
typedef struct box_gpu_binding_t {
    box_render_binding_t desc;      /**< What it binds */
    WGPUBindGroup group;            /**< Material group of desc, NULL until it is first bound */
    uint32_t anisotropy;            /**< Anisotropic samples of the sampler of group */
    WGPUBindGroup self;             /**< Material group of desc with the layers that sample the
                                     *   image of self_target bound to their defaults, for the
                                     *   draws into that target */
    uint32_t self_target;           /**< Target self was made for, 0 for none */
    uint32_t self_anisotropy;       /**< Anisotropic samples of the sampler of self */
    int64_t sampled;                /**< Frame of the last packet that marked its texture graphs
                                     *   sampled */
    box_gpu_blend_group_t blend;    /**< Blend group of a binding with texture_blend */
    WGPUBuffer layer_values;        /**< Uniform buffer of desc.layers.values, NULL without
                                     *   texture_layers */
    box_gpu_layer_group_t layers;   /**< Layers group of a binding with texture_layers */
    box_gpu_layer_group_t self_layers; /**< Layer bindings with defaults for any layer that
                                 *   samples the current target */
} box_gpu_binding_t;

/** Streams an instance bind group binds, by its layout */
typedef enum box_gpu_instance_binds_t {
    BOX_GPU_INSTANCE_TRANSFORMS = 0, /**< transform_layout: transforms, surface assets, surfaces */
    BOX_GPU_INSTANCE_ALL = 1,       /**< instance_layout: every stream and the material table */
    BOX_GPU_INSTANCE_MATERIALS = 2  /**< material_instance_layout: all but the frame stream */
} box_gpu_instance_binds_t;

/** Bind group of an instance page with a buffer of surface assets: a page of the mesh pool, which
 * holds those of its meshes, or the buffer of a mesh with its own */
typedef struct box_gpu_instance_group_t {
    WGPUBuffer assets;              /**< The surface assets it binds, held */
    int32_t binds;                  /**< box_gpu_instance_binds_t, the layout it is made for */
    WGPUBindGroup group;            /**< The bind group */
} box_gpu_instance_group_t;

/** A buffer the main thread created by handle */
typedef struct box_gpu_buffer_t {
    WGPUBuffer buffer;              /**< The buffer */
    uint64_t size;                  /**< Bytes of the buffer */
    uint32_t usage;                 /**< box_render_buffer_usage_t flags */
    WGPUBindGroup instances;        /**< Binds the streams of the instance page whose transform
                                     *   stream it is for the draws of meshes without surface
                                     *   assets (instance_layout), made on use */
    WGPUBindGroup transforms;       /**< The same without the shading stream, for the passes
                                     *   that read no material (transform_layout) */
    WGPUBindGroup materials;        /**< The same without the frame stream, for the wire draws
                                     *   of the batches with a WindSway
                                     *   (material_instance_layout) */
    ecs_vec_t asset_groups;         /**< box_gpu_instance_group_t, binds the page with a buffer
                                     *   of surface assets, made on use */
    int64_t counted;                /**< Resolve of the batches that last listed the page
                                     *   (box_gpu_batches_t.mark) */
    uint64_t version;               /**< Write that last changed it, unique across buffers */
    WGPUBuffer composed;            /**< World records the compose pass writes from a transform
                                     *   or frame stream of a mover page, which the passes bind in
                                     *   place of the stream; NULL for any other buffer */
    box_gpu_group_t compose_group;  /**< Binds the streams of its mover page to the compose pass,
                                     *   kept on its transform stream */
    uint64_t compose_key;           /**< Hash of the versions of what the last compose of its
                                     *   mover page read, kept on its transform stream, 0 for
                                     *   none */
} box_gpu_buffer_t;

/** State of a readback of the backend: a mappable copy of what its passes wrote */
typedef enum box_gpu_readback_state_t {
    BOX_GPU_READBACK_FREE,          /**< Unused */
    BOX_GPU_READBACK_RECORDING,     /**< The passes of the packet being rendered write into it */
    BOX_GPU_READBACK_WRITTEN,       /**< Submitted, resolved or copied a packet later */
    BOX_GPU_READBACK_COPIED,        /**< The copy is recorded, mapped once it was submitted */
    BOX_GPU_READBACK_MAPPING,       /**< Waiting for the map (box_gpu_readback_poll) */
    BOX_GPU_READBACK_MAPPED,        /**< Mapped, the copy can be read */
    BOX_GPU_READBACK_FAILED         /**< The map failed */
} box_gpu_readback_state_t;

/** A mappable copy of what passes of the backend wrote, on its way back to the main thread */
typedef struct box_gpu_readback_t {
    WGPUBuffer buffer;              /**< The MapRead and CopyDst copy */
    uint64_t size;                  /**< Bytes of the buffer */
    uint64_t used;                  /**< Bytes copied into it, the bytes mapped */
    int32_t state;                  /**< box_gpu_readback_state_t */
    int64_t frame;                  /**< Frame of the packet it was copied in */
    int32_t purpose;                /**< box_render_map_purpose_t, counted when it maps */
} box_gpu_readback_t;

/** The cluster buffer of a view in a target and the read back of the entries its pass allocated */
typedef struct box_gpu_cluster_t {
    WGPUBuffer buffer;              /**< Allocated entries, offset and count per cluster, list */
    uint64_t entries;               /**< Entries the light and probe index list holds */
    WGPUBuffer readback;            /**< Mappable copy of the allocated entries */
    int32_t state;                  /**< Free, copied, mapping, mapped or failed */
    int64_t frame;                  /**< Frame of the packet the copy was recorded in */
    int64_t stamp;                  /**< Cull pass the view last bound the buffer in */
    uint64_t copied;                /**< Entries the list held in the pass of the read back in
                                     *   flight */
    int64_t oversized;              /**< Cull pass from which every read back fit in a quarter
                                     *   of the list, -1 while one did not */
    uint64_t peak;                  /**< Most entries a pass allocated since oversized */
    bool cut;                       /**< The list is at its largest and a read back pass listed
                                     *   fewer lights or probes than reach, warned once */
} box_gpu_cluster_t;

/** The bytes the backend last wrote to a range of a buffer that only it writes, kept so that
 * writing the same bytes again is skipped: every write on the queue allocates a staging buffer */
typedef struct box_gpu_written_t {
    uint8_t *data;                  /**< The bytes, NULL before the first write */
    uint64_t size;                  /**< Bytes written */
    uint64_t capacity;              /**< Bytes data holds */
    uint64_t offset;                /**< Byte offset of the range in the buffer */
} box_gpu_written_t;

/** Fragments that fog themselves with the height fog of a view, box_gpu_height_fog_t.mode */
typedef enum box_gpu_height_fog_mode_t {
    BOX_GPU_HEIGHT_FOG_NONE,        /**< The view has no height fog */
    BOX_GPU_HEIGHT_FOG_ALL,         /**< Every fragment, and a draw fogs the background */
    BOX_GPU_HEIGHT_FOG_BLENDED      /**< Those drawn after the apply draw of the fog volumes,
                                     *   which fogs the opaque image after the volumes */
} box_gpu_height_fog_mode_t;

/** Height fog of a view, matching HeightFog in etc/shaders/include/view.wgsl */
typedef struct box_gpu_height_fog_t {
    float color[4];                 /**< Linear fog color, density */
    float params[4];                /**< Falloff, the time of the water line for a Water,
                                     *   base height, max opacity, 1 when lit */
    float sun[4];                   /**< Direction toward the sun, 1 when there is one */
    float sun_color[4];             /**< Sun radiance times its inscatter */
    float ambient[4];               /**< Ambient light times its inscatter, or the light of the
                                     *   room of a Water */
    float atmos[4];                 /**< 1 for the color of the atmosphere, phase g, sun and
                                     *   ambient inscatter */
    uint32_t mode[4];               /**< box_gpu_height_fog_mode_t, 1 for the body of the Water
                                     *   the near plane is under, 2 in its mirror, 1 for one
                                     *   seen out of a sector, 1 for one in a room */
    uint32_t sky[4];                /**< The fog color of the atmosphere as the view copies it
                                     *   from its image: the ambient and the glow, RGBA16F */
    float caustics[4];              /**< Caustics of that Water: the offset of its water frame, 1
                                     *   over its scale, its phase */
    float caustics_reach[4];        /**< Their strength, 0 for none, their depth and the sector of
                                     *   the Water, 0 for the outdoors */
} box_gpu_height_fog_t;

/** Uniforms of a view, written per target because the projection follows its size.
 *
 * The layout matches View in etc/shaders/include/view.wgsl.
 */
typedef struct box_gpu_view_uniforms_t {
    mat4 view_proj;                 /**< Projection times view matrix */
    mat4 view;                      /**< View matrix, the inverse of the camera transform */
    vec4 camera;                    /**< World position of the camera */
    vec4 viewport;                  /**< Render width and height in pixels, and their inverse */
    vec4 ambient_sky;               /**< Linear ambient light from above */
    vec4 ambient_ground;            /**< Linear ambient light from below */
    vec4 cluster;                   /**< Inverse projection scale of x and y, slice near, far */
    uint32_t lights[4];             /**< Directional lights, lights, 1 lit or 0 unlit (an
                                     *   impostor channel plus one), orthographic */
    uint32_t grid[4];               /**< Clusters per axis, reflection probes the clusters list */
    mat4 shadow_matrix[BOX_RENDER_SHADOW_CASCADES]; /**< World to shadow clip per cascade */
    vec4 shadow_depth;              /**< Clip depth range of each cascade over its half
                                     *   extent */
    vec4 shadow_bias;               /**< Depth added to the compared depth per cascade */
    vec4 shadow_offset;             /**< World offset along the geometric normal per cascade
                                     *   at grazing light */
    vec4 shadow_params;             /**< Fade start, shadow end, texel in uv, unused */
    vec4 shadow_edge;               /**< Margin a cascade box shrinks by in clip units, blend
                                     *   band in half extents, two unused */
    uint32_t shadow_config[4];      /**< Cascades, 0 without shadows, width of the tent
                                     *   filter in texels, two unused */
    uint32_t reflection[4];         /**< Probes of the reflection probe buffer the view samples,
                                     *   0 for none, 1 when the view ignores tints as the
                                     *   captures do, unused, 1 for a Surface texture */
    vec4 aerial;                    /**< Aerial perspective: km per world unit, inverse of the
                                     *   volume distance in km, its slices, 1 when the view
                                     *   applies it and 0 when not */
    vec4 environment;               /**< Environment: intensity, cosine and sine of the yaw, 1
                                     *   when the view is lit by a processed environment and 0
                                     *   when not */
    uint32_t spot_config[4];        /**< Tile records of the shadow atlas the view samples, 0
                                     *   without spot shadows, width of the tent filter in
                                     *   texels, two unused */
    vec4 spot_bias;                 /**< Depth bias and normal offset at grazing light in texels
                                     *   of a tile, two unused */
    vec4 cookie;                    /**< LightCookie of the first directional light: one over
                                     *   the world units its texture repeats over, height of its
                                     *   plane, threshold, softness */
    vec4 cookie_offset;             /**< Its offset in world units wrapped to the units its
                                     *   texture repeats over, strength, density of its clouds */
    vec4 cookie_x;                  /**< Local X axis of the light, w unused */
    vec4 cookie_y;                  /**< Local Y axis of the light, w unused */
    uint32_t cookie_config[4];      /**< Applied, LightCookieProjection or
                                     *   BOX_RENDER_COOKIE_CLOUDS, a byte per window of the
                                     *   clouds (view.wgsl), windows of the clouds */
    vec4 cookie_levels[BOX_GPU_COOKIE_LEVELS]; /**< Per window of the clouds, with c the
                                     *   coordinate of the finest scaled to it: what c adds to
                                     *   give its coordinate, and its place in the window */
    mat4 inv_view_proj;             /**< Inverse of view_proj, clip space of the target to
                                     *   world, which the blur of a DiffuseTransmission reads
                                     *   the depth of the opaque snapshot with */
    vec4 planar[BOX_PLANAR_REFLECTION_MAX]; /**< Per planar reflection slot: distortion, share
                                     *   of the width and height of the reflection array its
                                     *   image covers, mips of the array; 0 without an image */
    vec4 planar_owner[BOX_PLANAR_REFLECTION_MAX * 3]; /**< Rows of the transform of the
                                     *   instance of the shape of each slot */
    uint32_t planar_slots[4];       /**< Page slot plus one of the instance of the shape of
                                     *   each slot, 0 for none */
    vec4 ripple_a;                  /**< Field of WaterRipples of the scene (gpu_ripples.c):
                                     *   world XZ of the window corner, 1 / cell, strength */
    vec4 ripple_b;                  /**< World Y of its Water, tolerance, border cells, cell */
    uint32_t ripple_c[4];           /**< Resolution, texel of the window corner X and Z, 1 for a
                                     *   field and 0 without one */
    vec4 spectrum_a;                /**< Spectrum of WaterSpectrum of the scene
                                     *   (gpu_spectrum.c): world XZ offset of its tiles,
                                     *   detail, height scale */
    vec4 spectrum_b;                /**< 1 / world units of the tile of each cascade, unused */
    uint32_t spectrum_c[4];         /**< Cascades, 0 without a spectrum, three unused */
    int32_t origin[4];              /**< Render origin
                                     *   as box_gpu_origin_split packs it */
    mat4 prev_view_proj;            /**< view_proj of the previous frame the view rendered,
                                     *   view_proj without a valid history (temporal.c) */
    uint32_t temporal[4];           /**< Frames since the last reset of the history, 1 when it
                                     *   is valid, two unused */
    vec4 fog_grid;                  /**< Froxel grid of the fog volumes (gpu_fog_volume.c): the
                                     *   share of the grid the render size covers across and
                                     *   down, slices, 1 when the view has fog volumes */
    vec4 fog_range;                 /**< View depth of the near plane and of the far end of
                                     *   the grid, 1 for orthographic, unused */
    vec4 display;                   /**< How its 2D shapes show their colors: the adapted
                                     *   exposure scale of the view (copied from the exposure
                                     *   on the GPU, see box_gpu_display_copy), its
                                     *   tone map operator (0 none, 1 PBR Neutral, 2 Tony
                                     *   McMapface), 1 when the view scales or tone maps its
                                     *   image and 0 when not, unused */
    vec4 water_clip;                /**< World plane on whose negative side the sea does not
                                     *   draw in sectors, all zero for none (box_render_view_t) */
    vec4 shadow_plane;              /**< Dot with a world position gives the view depth the
                                     *   shadows fade and end by, in the camera that culls */
    vec4 ground;                    /**< Ground map of the scene (gpu_ground.c): local x and z
                                     *   of its first texel, meters between texels, texels
                                     *   along an edge, 0 without one */
    vec4 ground_plane;              /**< Local height of world height 0, three unused */
    vec4 cut;                       /**< Near clip of a view through a warp in framebuffer space
                                     *   (box_gpu_view_cut), all zero for none */
    vec4 spill_cut;                 /**< The same within spill_rect, where a body that passes the
                                     *   warp sticks out of it */
    vec4 spill_rect;                /**< Pixels it covers: left, top, right, bottom, all zero
                                     *   for none */
    box_gpu_height_fog_t height_fog; /**< Height fog (gpu_height_fog.c) */
} box_gpu_view_uniforms_t;

/** Camera a view culls with in a target, as box_gpu_lens_write makes it */
typedef struct box_gpu_lens_t {
    mat4 proj;                      /**< Projection for the size of the target */
    mat4 view;                      /**< View matrix */
    mat4 view_proj;                 /**< Projection times view matrix */
    vec4 camera;                    /**< World position, w 1 */
} box_gpu_lens_t;

_Static_assert(sizeof(box_gpu_view_uniforms_t) <= BOX_GPU_VIEW_STRIDE,
    "the uniforms of a view fit in its stride");

/** Binding of the planet light table in the view group, PlanetLight of planet_light.wgsl per
 * planet light slot */
#define BOX_GPU_PLANET_LIGHTS_BINDING (22)

/** Binding of the view group of the wave table of the Water materials
 * (BOX_RENDER_BUFFER_WATER_WAVES), water_wave_sets of mesh.wgsl */
#define BOX_GPU_WATER_WAVES_BINDING (24)

/** Binding of the view group of the heights of the field of WaterRipples of the scene of the
 * view, an r32float read only storage texture, water_ripple_heights of mesh.wgsl; a 1x1
 * zero texture without one. Its record is in the View uniform (ripple_a, ripple_b, ripple_c). */
#define BOX_GPU_RIPPLES_HEIGHTS_BINDING (25)

/** Binding of the view group of the foam of the field of WaterRipples of the scene of the view,
 * an r32float read only storage texture, water_ripple_foam of mesh.wgsl; the 1x1 zero
 * texture without one. */
#define BOX_GPU_RIPPLES_FOAM_BINDING (26)

/** Binding of the view group of the velocity of the field of WaterRipples of the scene of the
 * view, a read-only rgba32float storage texture in the addressing of the heights,
 * water_ripple_flow of mesh.wgsl.
 *
 * The world velocity of the water of a cell (xy) and its velocity relative to the frame of the
 * field (zw); the 1x1 zero texture without one. */
#define BOX_GPU_RIPPLES_FLOW_BINDING (27)

/** Binding of the view group of the slopes of the spectrum of WaterSpectrum of the scene of the
 * view, an rgba16float 2D array with mips sampled through the cookie sampler (binding 18),
 * water_spectrum of mesh.wgsl.
 *
 * A layer per cascade of the slope along X and Z, the height and the square of the slope; a 1x1
 * zero array without one. Its record is in the View uniform (spectrum_a, spectrum_b,
 * spectrum_c). */
#define BOX_GPU_SPECTRUM_BINDING (28)

/** Binding of the view group of the integrated froxel grid of the fog volumes of the view
 * (gpu_fog_volume.c), a 3D texture sampled through the aerial perspective sampler (binding 10),
 * fog_grid of fog_blend.wgsl, which blended draws fog themselves with.
 *
 * A texel of no light and full transmittance without one. Its slicing is in the View uniform
 * (fog_grid, fog_range). */
#define BOX_GPU_FOG_GRID_BINDING (29)

/** Binding of the view group of the ground map of the scene of the view (gpu_ground.c), an
 * R32Float texture of local ground heights, ground_map of mesh_layers.wgsl; 1x1 without one.
 * Its window is in the View uniform (ground, ground_plane). */
#define BOX_GPU_GROUND_BINDING (30)

/** Bindings of the view group, the highest binding plus one */
#define BOX_GPU_VIEW_BINDINGS (32)

/** Binding of the transmittance and sky irradiance LUT array of the planet lights in the view
 * group */
#define BOX_GPU_PLANET_LUTS_BINDING (23)

/** Binding of the shading block of the sectors of a view in the view group, sector_block of
 * sectors.wgsl */
#define BOX_GPU_SECTORS_BINDING (31)

/** Bytes of the shading block of a view, BOX_PORTAL_SHADE_MAX vec4, the uniform array the
 * forward pass binds; a multiple of the uniform offset alignment */
#define BOX_GPU_SECTORS_SIZE ((uint64_t)4096 * 16)

/** Planet light of a slot in the view group, PlanetLight of planet_light.wgsl */
typedef struct box_gpu_planet_light_t {
    float center[4];                /**< World center, km per world unit, 0 for an empty slot */
    float radii[4];                 /**< Bottom and top radius in km, layer of its
                                     *   transmittance and sky irradiance LUTs, scale of its sky
                                     *   light */
    float sun[4];                   /**< Direction toward its sun, w the angular radius of the
                                     *   sun disk in radians */
} box_gpu_planet_light_t;

/** Bytes of the planet light table */
#define BOX_GPU_PLANET_LIGHTS_SIZE \
    ((uint64_t)BOX_RENDER_PLANET_LIGHT_MAX * sizeof(box_gpu_planet_light_t))

/** The webgpu backend: device, shared objects and targets */
typedef struct box_gpu_t {
    WGPUInstance instance;          /**< The instance */
    WGPUAdapter adapter;            /**< The adapter */
    WGPUDevice device;              /**< The device */
    WGPULimits limits;              /**< Limits of the device, read once when it is created;
                                     *   undefined when the device does not tell */
    WGPUQueue queue;                /**< Queue of the device */
    WGPUBindGroupLayout blit_layout; /**< Bind group layout of the blit */
    WGPUPipelineLayout blit_pipeline_layout; /**< Pipeline layout of the blit */
    WGPUSampler sampler;            /**< Linear sampler of the blit */
    box_gpu_pipeline_set_t blits;   /**< Blit pipeline per color format */
    WGPUBindGroupLayout mip_layout; /**< Bind group layout of the mip dispatches of blit.wgsl */
    WGPUPipelineLayout mip_pipeline_layout; /**< Pipeline layout of the mip dispatches */
    box_gpu_compute_set_t mips_stored; /**< Pipeline of the mip dispatches */
    struct box_gpu_progress_t *progress; /**< The startup progress pass, ready before any
                                     *   other shader (gpu_progress.c) */
    WGPUBindGroupLayout view_layout; /**< Bind group layout of the view uniforms */
    WGPUBindGroupLayout material_layout; /**< Bind group layout of the texture layers */
    WGPUBuffer draw_kinds;          /**< DrawKind of mesh.wgsl of every kind, a
                                     *   BOX_GPU_DRAW_KIND_STRIDE apart (box_gpu_draw_kind) */
    ecs_vec_t samplers;             /**< box_gpu_sampler_t, created on use */
    ecs_vec_t placeholders;         /**< box_gpu_placeholder_entry_t, created on use */
    box_gpu_texture_t *white;       /**< Default of the albedo, emissive and ORM layers */
    box_gpu_texture_t *flat;        /**< Default of the normal layer, an unperturbed normal */
    box_gpu_texture_t *no_cookie;   /**< 1x1 white R8 texture bound as the light cookie of the
                                     *   views without one */
    ecs_map_t textures;             /**< Handle to box_gpu_texture_t */
    ecs_vec_t texture_pages;        /**< box_gpu_texture_page_t*, the pages of small textures */
    ecs_map_t bindings;             /**< BOX_RENDER_BINDING handle to box_gpu_binding_t */
    box_gpu_binding_t binding_none; /**< Binding of the batches that bind no textures */
    ecs_vec_t mips;                 /**< uint32_t, textures whose mip levels are not generated */
    uint32_t texture_serial;        /**< Serial of the last image written into a texture */
    uint32_t texture_generation;    /**< Generation of the last texture object created or
                                     *   destroyed, which the bind group caches compare */
    WGPUBindGroupLayout blend_layout; /**< Bind group layout of the texture_blend variant */
    WGPUTextureView blend_flat_heights; /**< One slice array view of white, the heights a blend
                                     *   with a contrast of 0 binds and does not sample */
    const box_gpu_layout_t *blend_mesh_layout; /**< Layouts of the texture_blend variant of
                                     *   the forward pass: mesh_layout with blend_layout */
    struct box_gpu_blends_t *blends; /**< Texture arrays and layer buffers of the TextureBlend
                                     *   and TextureLayers bindings (gpu_texture_blend.h) */
    WGPUBindGroupLayout layer_layout; /**< Bind group layout of the layers variant of the
                                     *   plain mesh pipelines, made on first use */
    WGPUBindGroupLayout blend_layer_layout; /**< Bind group layout of the layers variant of the
                                     *   texture_blend pipelines, made on first use */
    const box_gpu_layout_t *layer_mesh_layout; /**< mesh_layout with layer_layout */
    const box_gpu_layout_t *blend_layer_mesh_layout; /**< mesh_layout with
                                     *   blend_layer_layout */
    struct box_gpu_batches_t *batches; /**< What the batches of the packet resolved to, with
                                     *   their bindings (gpu_batch.h) */
    uint32_t mesh_serial;           /**< Mesh creates, replacements and destroys applied, which
                                     *   the caches keyed on a mesh compare */
    const box_gpu_layout_t *mesh_layout; /**< Layouts of the forward pass */
    WGPUBindGroupLayout prepass_empty_layout; /**< An empty bind group layout */
    WGPUBindGroup prepass_empty;    /**< The empty bind group of prepass_empty_layout */
    struct box_gpu_terrain_t *terrain; /**< Terrain sampling, walks and bakes (gpu_terrain.h) */
    struct box_gpu_probe_volumes_t *probe_volumes; /**< Irradiance probe volumes (gpu_bake.h) */
    struct box_gpu_reflections_t *reflections; /**< Reflection probe cubemaps and their passes
                                     *   (gpu_bake.h) */
    ecs_map_t forward;          /**< Cached forward and depth pipelines by box_gpu_forward_key,
                                 *   including failed requests */
    ecs_map_t forward_prewarmed;    /**< Format, scene features and prepass flag of the views
                                     *   whose pipelines box_gpu_draw_prewarm requested since
                                     *   the last box_gpu_forward_reset */
    ecs_map_t forward_previous; /**< Previous forward pipelines retained by key until
                                 *   replacements are ready */
    struct box_gpu_lights_t *lights; /**< Cluster pass and the light bindings of the views
                                     *   without lights (gpu_light.h) */
    struct box_gpu_cookies_t *cookies; /**< Baked cookie of the clouds of a CloudLayer
                                     *   (gpu_cookie.c) */
    WGPUBuffer view_buffer;         /**< Uniforms of the views of a target */
    int32_t view_capacity;          /**< Views the view buffer holds */
    ecs_vec_t view_data;            /**< Bytes of the view uniforms of a target */
    ecs_vec_t lenses;               /**< box_gpu_lens_t per view slot of the target */
    ecs_vec_t view_unfogged;        /**< int32_t per view slot: the slot of a copy of its uniforms
                                     *   with unfogged blended draws, which the draws before the fog
                                     *   in front of its glass bind; -1 without fog volumes */
    double origin[3];               /**< Render origin of the packet being rendered, which the
                                     *   world data on the GPU is relative to */
    struct box_gpu_shadows_t *shadows; /**< Shadow pass, shadow maps and atlases
                                     *   (gpu_shadow.h) */
    WGPUBindGroupLayout instance_layout; /**< Binds instance page streams: 0 transforms, 1 surface
                                     *   assets, 2 shading, 3 surfaces, 4 material table, 5 frames;
                                     *   forward pass and alpha tested casters */
    WGPUBindGroupLayout transform_layout; /**< instance_layout without the shading stream: the
                                     *   cull, the shadow casters and the capture cull */
    WGPUBindGroupLayout material_instance_layout; /**< instance_layout without the frame
                                     *   stream: the wire draws of the batches with a WindSway,
                                     *   whose wire mesh group leaves no room for more */
    WGPUBuffer no_assets;           /**< One zero vec4, the surface assets of the draws of
                                     *   meshes without any */
    WGPUBuffer no_surfaces;         /**< One zero box_render_surface_t, the surface stream of
                                     *   the pages without one, the plain mesh and 2D pages */
    WGPUBuffer no_frames;           /**< One zero box_render_transform_t, the frame stream of
                                     *   the pages without one, all but the frame pages */
    WGPUBuffer no_materials;        /**< One default material record, the material table of
                                     *   the draws before the main thread sent one */
    WGPUBuffer no_water_waves;      /**< A zero wave table, bound by the view groups before
                                     *   the main thread sent one: no waves */
    struct box_gpu_cull_t *cull;    /**< Cull pass state (gpu_cull.h) */
    struct box_gpu_bundles_t *bundles; /**< Render bundles of draw captures (gpu_bundle.h) */
    struct box_gpu_scatter_t *scatter; /**< Scatter pass (gpu_scatter.c) */
    struct box_gpu_compose_t *compose; /**< Compose pass (gpu_compose.c) */
    ecs_map_t meshes;               /**< Handle to box_gpu_mesh_t */
    ecs_vec_t mesh_pages;           /**< box_gpu_mesh_page_t, the pages of the mesh pool */
    uint64_t mesh_ids;              /**< Last id given to a mesh */
    WGPUTextureView clear_view;     /**< Image of the target being rendered not cleared yet,
                                     *   which the first pass that loads it clears instead
                                     *   (box_gpu_target_clear_load), NULL once cleared */
    WGPUColor clear_color;          /**< Linear clear color of that target */
    bool polled;                    /**< The device was polled for the packet being rendered
                                     *   (box_gpu_poll) */
    WGPUDevice paced_device;        /**< Device the submissions of paced were made on */
    uint64_t paced[BOX_GPU_FRAMES_IN_FLIGHT]; /**< Submission index of each frame in flight */
    int32_t paced_count;            /**< Frames in paced */
    int32_t paced_next;             /**< Entry of paced the next frame writes */
    ecs_map_t buffers;              /**< Handle to box_gpu_buffer_t */
    struct box_gpu_copier_t *copier; /**< Staging buffer and scratch of the copies between
                                     *   buffers (gpu_copy.c) */
    ecs_map_t targets;              /**< Handle to box_gpu_target_t */
    ecs_map_t shaders;              /**< Handle to box_gpu_shader_t */
    ecs_vec_t held_compiles;        /**< box_gpu_compile_t* whose outcome arrived during a
                                     *   delayed compile delivery, oldest first (gpu_shader.c) */
    ecs_vec_t results;              /**< box_render_shader_result_t not yet taken */
    ecs_os_mutex_t lock;            /**< Protects the counters and the results */
    box_render_gpu_options_t options_set; /**< Options box_render_gpu_set_options set, under
                                     *   the lock */
    box_render_gpu_options_t options; /**< Options of this packet, render thread only: a copy
                                     *   of options_set taken before the packet */
    box_render_gpu_device_t device_info; /**< The device box_render_gpu_device reads, under
                                     *   the lock */
    ecs_vec_t timings;              /**< box_render_gpu_timing_t not yet taken, under the lock */
    struct box_gpu_profile_t *profile; /**< Timestamps of the passes (gpu_profile.c), created
                                     *   when the timing or BOX_GPU_PROFILE first needs them */
    bool profile_log;               /**< The BOX_GPU_PROFILE environment variable is set: the
                                     *   passes are timed and their means logged */
    char *shader_salt;              /**< Suffix of the entry point names of the shader
                                     *   modules and pipelines, which keeps the compiles out of
                                     *   the shader caches, NULL to use the caches */
    uint64_t buffer_writes;         /**< Writes to buffers, the version of the last one */
    box_render_gpu_stats_t stats;   /**< Counters and gauges read by the main thread */
    box_render_gpu_counters_t pending; /**< Counter changes not yet published, render thread
                                     *   only */
    box_render_gpu_gauges_t gauge;  /**< Gauges not yet published, render thread only */
    ecs_os_thread_id_t thread;      /**< Thread that ran init, the only one using the device */
    uint32_t canvas;                /**< Target presented on the page canvas, 0 for none */
    box_gpu_effects_t *effects;     /**< Effect passes of the views */
    box_gpu_gtao_t *gtao;           /**< Ambient occlusion of the views */
    box_gpu_ground_t *ground;       /**< Ground maps of the scenes */
    struct box_gpu_histories_t *histories; /**< Histories of the views and the history
                                     *   textures of the temporal passes (gpu_history.c) */
    box_gpu_transmission_t *transmission; /**< Opaque snapshots of transmission */
    box_gpu_portal_stencil_t *portal_stencil; /**< Portal marks of the views */
    uint32_t rendering;             /**< Target that is rendering, materials cannot sample it */
    bool timestamps;                /**< The device has timestamp queries */
    bool clip_distances;            /**< The device has clip distances */
    bool first_instance;            /**< The device has indirect-first-instance: indirect draw
                                     *   arguments hold the first visible entry of their run, so a
                                     *   pass binds a page's visible slots once, not per draw */
    bool texture_bc;                /**< The device has texture-compression-bc */
    bool texture_astc;              /**< The device has texture-compression-astc */
    box_gpu_bake_t *bake;           /**< Probe captures, created on the first capture */
    box_gpu_atmos_t *atmosphere;    /**< Atmosphere passes */
    ecs_map_t environments;         /**< Handle to box_gpu_environment_t* */
    struct box_gpu_env_image_t *environment_image; /**< Conversion of environment images,
                                                    *   created by the first image */
    box_gpu_particles_t *particles; /**< Particle passes */
    struct box_gpu_grass_t *grass;  /**< Grass passes and the blades of the Grass entities */
    struct box_gpu_pcg_t *pcg;      /**< GPU placement of pcg.Area entities, created by the
                                     *   first batch */
    box_gpu_ripples_t *ripples;     /**< Fields of WaterRipples */
    box_gpu_spectra_t *spectra;     /**< Spectra of WaterSpectrum */
    struct box_gpu_impostor_t *impostor; /**< Impostor frame copies, created by the first */
    box_gpu_fog_volumes_t *fog_volumes; /**< Fog volume draws */
    box_gpu_star_fields_t *star_fields; /**< Star field draws */
    box_gpu_height_fogs_t *height_fog; /**< Background draws of the height fogs */
    box_gpu_planets_t *planets;     /**< Planet atmosphere shell draws */
    box_gpu_debug_t *debug;         /**< Debug passes of the views */
    box_gpu_outline_t *outline;     /**< Outlines of the views */
    box_gpu_planar_t *planar;       /**< Planar reflections of the views */
    struct box_gpu_env_process_t *environment_process; /**< Processing of the environments,
                                                        *   created on first use */
    struct box_gpu_env_background_t *environment_background; /**< Background draw of the
                                                              *   views, created on first use */
    WGPUTextureView no_environment; /**< Black cube of one texel per face, bound by views
                                     *   without an environment */
    WGPUBuffer no_environment_sh;   /**< Zero SH uniform of views without an environment */
    ecs_vec_t captures;             /**< box_gpu_capture_t* whose readback is mapping */
    box_gpu_capture_writer_t *capture_writer; /**< Writer of the PNG files of the captures,
                                     *   started by the first capture */
    box_gpu_layouts_t *layouts;     /**< Bind group and pipeline layouts, created on first use */
    struct box_gpu_pipelines_t *pipelines; /**< Render and compute pipelines created in the
                                     *   background, created by the first request */
    bool pipeline_wait;             /**< Requests of this packet wait for their pipeline:
                                     *   natively, a headless run or a packet that captures */
    struct box_gpu_texgraphs_t *texture_graphs; /**< Texture graphs, their programs and
                                     *   intermediates, created by the first graph or kind */
    ecs_vec_t graph_results;        /**< box_render_texture_graph_result_t not yet taken, under
                                     *   the lock */
    ecs_vec_t graph_requests;       /**< box_render_texture_read_t, readbacks the main thread
                                     *   requested, under the lock */
    ecs_vec_t graph_reads;          /**< box_render_texture_read_t, delivered readbacks not yet
                                     *   taken, under the lock */
    uint64_t texture_graph_cached_bytes; /**< Bytes of the cached texture graph values */
    bool lost;                      /**< The device was lost, the ring recreates it */
    bool lose;                      /**< Destroy the device before the next packet, which
                                     *   loses it as a driver reset does, under the lock */
} box_gpu_t;

/** Render and compute pipelines of the backend and the workers that create them */
typedef struct box_gpu_pipelines_t box_gpu_pipelines_t;

/** The device errors a creation on a thread reports, which box_gpu_on_error hands to it instead
 * of counting them. Natively error scopes belong to the device, not to a thread, so a scope
 * cannot tell a creation on the render thread from one on a pipeline worker. */
typedef struct box_gpu_error_capture_t {
    char *message;                  /**< The first error, NULL without one */
    bool failed;                    /**< An error was reported */
} box_gpu_error_capture_t;

#ifdef __EMSCRIPTEN__
/** Stand in for the wgpu-native poll, which the browser has no equivalent of.
 *
 * The browser maps buffers from its event loop, so a readback that waits inside a frame never
 * completes there; the web build does not record captures and aborts a blocking readback.
 *
 * @param device The device
 * @param wait Whether to wait for the queue
 * @param index Unused submission index
 * @return Never returns
 */
static inline WGPUBool wgpuDevicePoll(
    WGPUDevice device,
    WGPUBool wait,
    const void *index)
{
    (void)device;
    (void)wait;
    (void)index;
    ecs_abort(ECS_UNSUPPORTED, "blocking GPU readback is not available in the browser");

    return 0;
}
#endif

#endif

#endif
