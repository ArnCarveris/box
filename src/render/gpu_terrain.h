/**
 * @file render/gpu_terrain.h
 * @brief Terrain masks, bakes and sampled terrains of the webgpu backend.
 */

#ifndef BOX_RENDER_GPU_TERRAIN_H
#define BOX_RENDER_GPU_TERRAIN_H

#include "gpu.h"
#include "packet_texture_graph.h"

#ifdef BOX_RENDER_WGPU

/** Bytes of the grid of a sampled terrain without cells */
#define BOX_GPU_TERRAIN_SAMPLE_EMPTY (16u)

/** Layers of the bake atlas of a terrain grid mesh: the albedo with the occlusion, the normal
 * with the roughness and metallic, and the sun and the ambient occlusion of the heights */
#define BOX_GPU_TERRAIN_BAKE_LAYERS (3)

/** Format of the layers of the bake atlas of a terrain grid mesh */
#define BOX_GPU_TERRAIN_BAKE_FORMAT (WGPUTextureFormat_RGBA8Unorm)

/** An atlas of the cells of the slots of a terrain grid mesh, made again with more rows when a
 * slot does not fit */
typedef struct box_gpu_terrain_atlas_t {
    WGPUTexture texture;            /**< The atlas, NULL until a tile needs a cell */
    WGPUTextureView view;           /**< View of the atlas */
    uint32_t texels;                /**< Texels along an edge of a tile, the height of a cell */
    uint32_t columns;               /**< Cells across the atlas */
    uint32_t rows;                  /**< Cells down the atlas */
    uint32_t version;               /**< Texture generation taken when the atlas is made again,
                                     *   so the blend groups that bound it bind the new one */
} box_gpu_terrain_atlas_t;

/** What a cell of the bake atlas of a terrain grid mesh was baked from */
typedef struct box_gpu_terrain_bake_key_t {
    uint32_t serials[4];            /**< Serials of the heights, the rough heights, the masks
                                     *   and the coarse masks copied into the slot */
    uint64_t material;              /**< Hash of the material group and the layer values */
    uint32_t sun;                   /**< Quantized direction of the sun, 0 for none */
    uint32_t baked;                 /**< 1 once the cell holds a bake */
} box_gpu_terrain_bake_key_t;

/** The slots and atlases of a grid mesh of terrain tiles */
typedef struct box_gpu_terrain_mesh_t {
    uint32_t *serials;              /**< Serials of the heights and of the rough heights copied
                                     *   into each slot of its surface assets, two per slot, 0
                                     *   for none */
    int32_t slots;                  /**< Slots its surface assets hold */
    uint64_t slot_size;             /**< Bytes of a slot */
    box_gpu_terrain_atlas_t masks;  /**< Masks of the tiles, a cell twice as wide as high per
                                     *   slot (box_render_terrain_height_t) */
    uint32_t *mask_serials;         /**< Serials of the masks and the coarse masks copied into
                                     *   each cell, two per slot, 0 for none */
    WGPUTextureFormat mask_format;  /**< Format of the mask atlas, that of the masks */
    box_gpu_terrain_atlas_t control; /**< Control of the tiles with a biome, a cell per slot
                                     *   (box_gpu_terrain_control_layout), RGBA8 */
    uint32_t control_cells;         /**< Cells along an edge of a tile of the control atlas */
    uint32_t control_cell;          /**< Intervals along an edge of a cell of the control atlas */
    uint64_t *control_keys;         /**< Hash of what each cell of the control atlas was resolved
                                     *   from, 0 for none, one per slot */
    uint64_t *control_reported;     /**< Tile and control revision of each cell last handed to
                                     *   the main thread, 0 for none */
    uint32_t *control_serials;      /**< Serial of the resolve of each cell, 0 for none */
    uint32_t texels;                /**< Texels along an edge of the heights of a tile, 0 before
                                     *   its first heights */
    box_gpu_terrain_atlas_t bake;   /**< Bakes of the tiles, BOX_GPU_TERRAIN_BAKE_LAYERS layers,
                                     *   a cell per slot (box_render_terrain_bake_t); the coarse
                                     *   bake right of a bake has half as many intervals */
    box_gpu_terrain_bake_key_t *bake_keys; /**< What each cell was baked from, one per slot */
} box_gpu_terrain_mesh_t;

/** A level of the uniforms of a sampled terrain (TerrainSampleLevel of terrain_sample.wgsl),
 * 32 bytes */
typedef struct box_gpu_terrain_sample_level_t {
    int32_t whole[2];               /**< Absolute x and z of the corner of the window of the
                                     *   level, whole meters */
    float rest[2];                  /**< The rest of the corner below a meter */
    float size;                     /**< Edge of a tile of the level in meters */
    float morph[2];                 /**< Distances of the focus from the center of a tile where
                                     *   its morph starts and ends */
    uint32_t first;                 /**< Index of the first cell of the level in the grid */
} box_gpu_terrain_sample_level_t;

/** The uniforms of a sampled terrain (TerrainSampleParams of terrain_sample.wgsl), 640 bytes */
typedef struct box_gpu_terrain_sample_params_t {
    uint32_t counts[4];             /**< Levels, cells along an edge of a window, vertices along
                                     *   an edge of a tile, foci */
    uint32_t layout[4];             /**< Floats of a row of the heights of a slot, floats of a
                                     *   slot, texels along an edge of the masks of a tile (0
                                     *   without masks), cells across the mask atlas */
    int32_t origin_whole[4];        /**< World x and z of the frame, whole meters, 1 when
                                     *   bounded, then tile cells | cell intervals << 9 | atlas
                                     *   cells across << 16 of a control atlas, else 0 */
    float origin[4];                /**< The rest of x and z, the extent of a bounded terrain and
                                     *   the y of the frame of the terrain relative to the render
                                     *   origin */
    float foci[4][4];               /**< Two foci per vec4, x and z relative to the corner of the
                                     *   window of level 0 */
    box_gpu_terrain_sample_level_t levels[BOX_RENDER_TERRAIN_LEVELS]; /**< The levels */
} box_gpu_terrain_sample_params_t;

/** The bindings of a terrain with TerrainSampled (box_gpu_terrain_samples) */
typedef struct box_gpu_terrain_sample_t {
    WGPUBuffer params;              /**< Uniform buffer of the params */
    WGPUBuffer grid;                /**< Storage buffer of the cells */
    uint64_t grid_size;             /**< Bytes of grid */
    box_gpu_terrain_sample_params_t written; /**< The params params holds */
    uint32_t *cells;                /**< The cells grid holds */
    int32_t cell_count;             /**< Cells in cells */
    box_gpu_group_t group;          /**< The bind group of terrain_sample_layout */
    int64_t frame;                  /**< Frame of the last packet that sampled the terrain */
} box_gpu_terrain_sample_t;

/** Backend state of the terrains: their sampling, the walk of the tiles of the last packet
 * and the bakes of a packet */
typedef struct box_gpu_terrain_t {
    WGPUBindGroupLayout sample_layout; /**< Bind group layout of a sampled terrain
                                     *   (terrain_sample.wgsl), compute, vertex and fragment */
    ecs_map_t samples;              /**< Terrain entity to its box_gpu_terrain_sample_t, the
                                     *   terrains the last packet sampled */
    WGPUBuffer none_params;         /**< Zero params of the sampled terrain of no terrain */
    WGPUBuffer none_grid;           /**< Empty grid of the sampled terrain of no terrain */
    WGPUBindGroup none;             /**< Binds them, the sampled terrain of terrain 0 */
    box_render_terrain_height_t *tiles; /**< The terrain tiles of the last packet whose
                                     *   heights and masks were walked (box_gpu_terrain_heights) */
    int32_t tile_count;             /**< Tiles in tiles, -1 before the first walk */
    uint32_t tile_textures;         /**< Texture serial of the backend after that walk */
    uint32_t tile_meshes;           /**< Mesh serial of the backend at that walk */
    uint64_t tile_stacks;           /**< Hash of the stacks of the packet of that walk */
    WGPUBindGroupLayout bake_layout; /**< Group 3 of the terrain bake pipelines: the
                                     *   terrain indices and the parameters of a bake, made on
                                     *   first use */
    const box_gpu_layout_t *bake_layouts[2]; /**< Layouts of the terrain bakes of the blend
                                     *   and the blend layers variants */
    WGPUBuffer bake_params;         /**< Parameters of the bakes of a packet, one per draw at
                                     *   a dynamic offset */
    uint64_t bake_params_size;      /**< Bytes of bake_params */
    WGPUBuffer bake_index;          /**< Terrain indices of the bakes of a packet */
    uint64_t bake_index_size;       /**< Bytes of bake_index */
    WGPUBuffer bake_slots;          /**< Instance slots of the bakes of a packet */
    uint64_t bake_slots_size;       /**< Bytes of bake_slots */
    WGPUTexture scratch;            /**< Image the bakes of a packet render into before
                                     *   they are copied into the bake atlases, which the
                                     *   material groups of the bakes sample */
    WGPUTextureView scratch_layers[3]; /**< View of each layer of the scratch */
    uint32_t scratch_texels;        /**< Texels of the bakes of a cell of the scratch */
    uint32_t scratch_columns;       /**< Cells across the scratch */
    WGPUTextureView bake_empty_view; /**< One texel array the terrain blends without a
                                     *   bake atlas bind */
    struct box_gpu_terrain_resolve_t *resolve; /**< The resolve of the tiles with a biome, made
                                     *   on first use */
} box_gpu_terrain_t;

/** Where a cell of the control atlas of a terrain grid mesh keeps the control of a tile, in
 * texels from the corner of the cell: the weights of its cells and of the cells of the next
 * coarser level, cell + 1 texels a cell, and the ids of both. */
typedef struct box_gpu_terrain_control_layout_t {
    uint32_t width;                 /**< Texels across the cell */
    uint32_t height;                /**< Texels down the cell */
    uint32_t coarse[2];             /**< Corner of the weights of the coarse cells */
    uint32_t ids[2];                /**< Corner of the ids of the cells of the tile */
    uint32_t coarse_ids[2];         /**< Corner of the ids of the coarse cells */
} box_gpu_terrain_control_layout_t;

/** Get the layout of a cell of a control atlas, which terrain.wgsl follows.
 *
 * @param cells Cells along an edge of a tile
 * @param cell Intervals along an edge of a cell
 * @param out Receives the layout
 */
void box_gpu_terrain_control_layout(
    uint32_t cells,
    uint32_t cell,
    box_gpu_terrain_control_layout_t *out);

/** Resolve the rule images of a tile with a biome into its cell of the control atlas of its
 * grid mesh when they or its stack changed, or grow the atlas to hold the cell.
 *
 * @param gpu The backend
 * @param packet The packet, with the stacks
 * @param m The grid mesh of the tile
 * @param h The tile, with a stack
 * @param grow Make the atlas hold the cell instead of resolving
 * @return Whether the tile is resolved, false while a pipeline or an image is missing
 */
bool box_gpu_terrain_resolve_tile(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    box_gpu_mesh_t *m,
    const box_render_terrain_height_t *h,
    bool grow);

/** Create the resolve state of the backend, without its device objects.
 *
 * @param gpu The backend, with its terrain state
 */
void box_gpu_terrain_resolve_init(
    box_gpu_t *gpu);

/** Get the size of an atlas of cells, a cell per slot, grown to hold the cell of a slot: as
 * many columns as the device fits, up to a most, and twice the rows, at least the row of the
 * slot.
 *
 * @param gpu The backend
 * @param slot The slot
 * @param width Texels across a cell
 * @param height Texels down a cell
 * @param most_columns Most columns
 * @param what What the cells hold, for the error of an atlas the device does not fit
 * @param columns Receives the columns
 * @param rows Rows of the atlas, 0 for none, receives the rows of the grown atlas
 * @return Whether the device fits the grown atlas
 */
bool box_gpu_terrain_atlas_grow(
    box_gpu_t *gpu,
    uint32_t slot,
    uint32_t width,
    uint32_t height,
    uint32_t most_columns,
    const char *what,
    uint32_t *columns,
    uint32_t *rows);

/** Most cells across the mask and control atlases of a grid mesh */
#define BOX_GPU_TERRAIN_MASK_COLUMNS (16u)

/** Start the resolves of a packet: deliver the readbacks of the resolves before and copy the
 * controls the tests requested.
 *
 * @param gpu The backend
 */
void box_gpu_terrain_resolve_begin(
    box_gpu_t *gpu);

/** End the resolves of a packet: submit them and copy the deficits of the tiles resolved.
 *
 * @param gpu The backend
 */
void box_gpu_terrain_resolve_end(
    box_gpu_t *gpu);

/** Release the resolve state of the backend.
 *
 * @param gpu The backend
 */
void box_gpu_terrain_resolve_fini(
    box_gpu_t *gpu);

/** Copy the heights of the terrain tiles of a packet into the surface assets of their grid
 * meshes (box_render_terrain_height_t): the assets of a mesh grow to hold its highest slot, and
 * a slot is copied when the image of its texture changed since it was copied there.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_terrain_heights(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Bake the material of the terrain tiles of a packet that changed into the bake atlases of
 * their grid meshes (box_render_terrain_bake_t), once per packet, with the view group of the
 * first view that draws their scene.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param v The view
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 */
void box_gpu_terrain_bake(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot);

/** Release the slots and atlases of a terrain grid mesh, when it has them.
 *
 * @param m The mesh
 */
void box_gpu_terrain_mesh_free(
    box_gpu_mesh_t *m);

/** Create the terrain state of the backend (gpu->terrain, published under the lock) with the
 * bind group layout of the sampled terrains (terrain_sample.wgsl).
 *
 * @param gpu The backend
 */
void box_gpu_terrain_init(
    box_gpu_t *gpu);

/** Release the bindings of the sampled terrains and their layout, the layouts, buffers and
 * placeholder of the terrain bakes, and the terrain state of the backend.
 *
 * @param gpu The backend
 */
void box_gpu_terrain_fini(
    box_gpu_t *gpu);

/** Get the bake atlas a terrain blend binds and its layout in the BlendUniforms: the view of
 * the bake atlas of the grid mesh of the blend, else an empty one.
 *
 * @param gpu The backend
 * @param blend The blend record
 * @param layout Receives texels of a bake | cells across << 16, 0 without an atlas
 * @param version Receives the version of the atlas, 0 without one
 * @return The view
 */
WGPUTextureView box_gpu_terrain_bake_view(
    box_gpu_t *gpu,
    const box_render_texture_blend_t *blend,
    uint32_t *layout,
    uint32_t *version);
/** Write the bindings of the TerrainSampled terrains of a packet (box_render_terrain_sample_t)
 * after box_gpu_terrain_heights copied their heights: params and cells on change (a cell without
 * heights as no tile), the bind group when the grid mesh assets or mask atlas were made again.
 *
 * The bindings of the terrains the packet does not sample are released.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_terrain_samples(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Run the batches of GPU placement of a packet (gpu_pcg.c) after box_gpu_terrain_samples bound
 * their terrains, and take the records of the batches read back.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_pcg_run(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Free the GPU placement of the backend.
 *
 * @param gpu The backend
 */
void box_gpu_pcg_fini(
    box_gpu_t *gpu);

/** Get the bind group of a sampled terrain, for the passes whose compute or vertex stages read it
 * with terrain_sample.wgsl at the group of terrain_sample_layout.
 *
 * @param gpu The backend
 * @param terrain The terrain entity, 0 for no terrain: zero params and an empty grid
 * @return The group, valid until the next packet, NULL when the last packet did not sample it
 * or before the terrain state of the backend exists
 */
WGPUBindGroup box_gpu_terrain_sample_group(
    box_gpu_t *gpu,
    ecs_entity_t terrain);

/** Create the state of the ground maps of the scenes (gpu_ground.c).
 *
 * @param gpu The backend
 */
void box_gpu_ground_init(
    box_gpu_t *gpu);

/** Free the state of the ground maps.
 *
 * @param gpu The backend
 */
void box_gpu_ground_fini(
    box_gpu_t *gpu);

/** Count the layer entities whose altitude is above the ground: the ground maps are sampled only
 * while one exists.
 *
 * @param gpu The backend
 * @param was Values the layer had, NULL for a new layer
 * @param values Values it has now, NULL for a released layer
 */
void box_gpu_ground_layers(
    box_gpu_t *gpu,
    const box_render_texture_layer_t *was,
    const box_render_texture_layer_t *values);

/** Sample the ground of the scenes of the packet into their ground maps: the first terrain
 * with TerrainSampled of a scene, in a window around the render origin, when a layer measures
 * its altitude above the ground. After box_gpu_terrain_samples.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_ground_render(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Write the ground map of a scene into the uniforms of a view (ground, ground_plane).
 *
 * @param gpu The backend
 * @param scene The scene of the view
 * @param origin The render origin
 * @param u The uniforms
 */
void box_gpu_ground_uniforms(
    const box_gpu_t *gpu,
    ecs_entity_t scene,
    const double *origin,
    box_gpu_view_uniforms_t *u);

/** Get the ground map of a scene the view group binds, a 1x1 map without one.
 *
 * @param gpu The backend
 * @param scene The scene of the view
 * @return The view
 */
WGPUTextureView box_gpu_ground_view(
    const box_gpu_t *gpu,
    ecs_entity_t scene);

#endif

#endif
