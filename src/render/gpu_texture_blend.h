/**
 * @file render/gpu_texture_blend.h
 * @brief Internals of the texture arrays and bind groups of the TextureBlend and TextureLayers
 * batches of the webgpu backend, shared by gpu_texture.c, gpu_material_group.c and
 * gpu_blend_array.c.
 */

#ifndef BOX_RENDER_GPU_TEXTURE_BLEND_H
#define BOX_RENDER_GPU_TEXTURE_BLEND_H

#include "gpu.h"
#include "gpu_terrain.h"
#include "packet_terrain.h"
#include "packet_texture_graph.h"

#ifdef BOX_RENDER_WGPU

/** Layers below this one sample color: albedo and emissive, decoded from sRGB */
#define BOX_GPU_COLOR_LAYERS (2)

/** The texture arrays and layer buffers of the TextureBlend and TextureLayers bindings, kept
 * across packets */
typedef struct box_gpu_blends_t {
    ecs_vec_t arrays;               /**< box_gpu_blend_array_t*, texture arrays of the blend and
                                     *   layers groups */
    ecs_map_t array_lookup;         /**< Hash of a key to the first array with it */
    ecs_map_t layer_buffers;        /**< Layer entity to its box_gpu_layer_buffer_t */
    WGPUBuffer layer_none;          /**< Zero TextureLayer of the slots without a layer, made
                                     *   with the layouts of the layers variants */
    uint32_t serial;                /**< texture_serial when the arrays last compared the images
                                     *   of their sources */
    int64_t frame;                  /**< Packets the caches have seen */
    int64_t binds;                  /**< Blend groups made, the serial of the last one */
    bool arrays_stale;              /**< A group let go of an array since the arrays no group
                                     *   uses were last released */
    bool retry;                     /**< An array of the packet could not be built yet, so the
                                     *   groups keep checking their arrays */
    WGPUBindGroupLayout encode_layout; /**< Bindings of the encode passes of the palette
                                     *   arrays: the level of the slice */
    WGPUPipelineLayout encode_pipeline_layout; /**< Pipeline layout of the encode passes */
    box_gpu_pipeline_set_t encoders; /**< Encode pipeline per codec and map */
} box_gpu_blends_t;

/** Bindings of the blend group (blend_layout), fs_blend of mesh.wgsl: the emissive layer and the
 * sampler at the bindings of the plain group, then the arrays, the mask, the uniforms and the
 * heights */
#define BOX_GPU_BLEND_EMISSIVE (1)
#define BOX_GPU_BLEND_SAMPLER (4)
#define BOX_GPU_BLEND_ARRAYS (5)
#define BOX_GPU_BLEND_MASK (8)
#define BOX_GPU_BLEND_UNIFORMS (9)
#define BOX_GPU_BLEND_HEIGHTS (10)

/** Binding of the field atlas of the grid mesh of a terrain blend (terrain_bake of
 * terrain.wgsl), a one texel placeholder for the other blends; the bindings of the material
 * cache of a terrain blend follow it (BOX_GPU_BLEND_PAGES) */
#define BOX_GPU_BLEND_BAKE (18)

/** Entries of the blend group that box_gpu_texture_init makes blend_layout of.
 *
 * The fragment stage of fs_blend samples 16 textures: 9 of the view group (gpu_draw.c), the
 * emissive layer, the 4 arrays, the mask and the field atlas, which the device allows as it
 * requests the sampled textures the adapter offers.
 *
 * The material cache of a terrain blend adds 5 textures only terrain.wgsl reads. */
#define BOX_GPU_BLEND_ENTRIES (15)

/** BlendUniforms flag: the mask is loaded, else layer 0 shows alone */
#define BOX_GPU_BLEND_MASKED (1u)

/** BlendUniforms flag: the mask has a single channel, which weighs layers 0 and 1 by 1 - r, r */
#define BOX_GPU_BLEND_SINGLE (2u)

/** BlendUniforms flag of layer 0, shifted by the layer for the others: the layer has a height
 * image, else it is flat at 0.5 */
#define BOX_GPU_BLEND_HEIGHT (4u)

/** BlendUniforms flag: a TileTerrain, whose mask is its grid of kind indices and whose slices
 * are the atlases of its kinds */
#define BOX_GPU_BLEND_TILES (256u)

/** BlendUniforms flag: the palette of a Terrain with a biome, whose mask is the control atlas of
 * its grid mesh, read at the cells of the tile of a fragment (terrain_control of terrain.wgsl) */
#define BOX_GPU_BLEND_TERRAIN (512u)

/** BlendUniforms flag: the normals of the palette are ASTC luminance and alpha, x in red and y
 * in alpha */
#define BOX_GPU_BLEND_NORMAL_LA (1024u)

/** BlendUniforms of mesh.wgsl */
typedef struct box_gpu_blend_uniforms_t {
    float transforms[BOX_RENDER_BLEND_LAYERS][4]; /**< TextureTransform of each layer */
    uint32_t count;     /**< Slices of the arrays */
    uint32_t flags;     /**< BOX_GPU_BLEND_MASKED, BOX_GPU_BLEND_SINGLE, BOX_GPU_BLEND_HEIGHT */
    float contrast;     /**< TextureBlend.contrast, 0 samples no heights */
    uint32_t terrain;   /**< BOX_GPU_BLEND_TERRAIN: tile cells | cell intervals << 9 | atlas
                         *   cells across << 16; else 0 */
    uint32_t bake;      /**< BOX_GPU_BLEND_TERRAIN: texels along an edge of the bake of a tile
                         *   | cells across the bake atlas << 16, 0 without a bake atlas */
    uint32_t pad[3];    /**< Zero, aligns grass to 16 bytes */
    box_render_grass_far_t grass[BOX_RENDER_GRASS_FAR_MAX]; /**< BOX_GPU_BLEND_TERRAIN: the far
                         *   fields of the Grasses on the terrain (box_render_grass_far_of),
                         *   written every packet, zero past the last */
    box_render_terrain_material_t materials[BOX_RENDER_BLEND_SLICES]; /**< The material of
                         *   each slice of the palette of a Terrain with a biome */
    box_gpu_terrain_cache_uniforms_t cache; /**< BOX_GPU_BLEND_TERRAIN: its material cache,
                         *   which the cache copies in the order of the encoder; else zero */
} box_gpu_blend_uniforms_t;

/** Binding of the texture array of the layer maps in the layers group of the plain variant
 * (layer_maps of mesh_layers.wgsl); the blend variant binds them in the heights after the
 * heights of its layers */
#define BOX_GPU_LAYER_MAPS_BINDING (13)

/** Binding of the uniform buffer of the first layer, the others follow */
#define BOX_GPU_LAYER_UNIFORMS_BINDING (14)

/** Entries of the material group that box_gpu_texture_init makes material_layout of: the
 * texture slots, the sampler, the draw kind, the foam and the height map */
#define BOX_GPU_MATERIAL_ENTRIES (BOX_RENDER_TEXTURE_SLOTS + 4)

/** Entries of the layers group of the plain variant: the material group, the array and the four
 * layer buffers */
#define BOX_GPU_LAYER_ENTRIES (BOX_GPU_MATERIAL_ENTRIES + 1 + BOX_RENDER_LAYERS)

/** Entries of the layers group of the blend variant: the blend group and the four layer
 * buffers */
#define BOX_GPU_BLEND_LAYER_ENTRIES (BOX_GPU_BLEND_ENTRIES + BOX_RENDER_LAYERS)

/** Describe the bindings of the material group.
 *
 * @param out Receives BOX_GPU_MATERIAL_ENTRIES entries
 * @return The number of entries
 */
int32_t box_gpu_material_layout_entries(
    WGPUBindGroupLayoutEntry *out);

/** Describe the bindings of the blend group.
 *
 * @param out Receives BOX_GPU_BLEND_ENTRIES entries
 * @return The number of entries
 */
int32_t box_gpu_blend_layout_entries(
    WGPUBindGroupLayoutEntry *out);

/** Write the entries of a material group of textures, queueing the mips of its color layers.
 *
 * @param gpu The backend
 * @param textures Texture handles of the slots, the foam and the height map, 0 for the default
 * @param wrap TextureWrap of the sampler
 * @param anisotropy Anisotropic samples of the sampler
 * @param out Receives BOX_GPU_MATERIAL_ENTRIES entries
 * @return The number of entries
 */
int32_t box_gpu_material_entries(
    box_gpu_t *gpu,
    const uint32_t *textures,
    uint32_t wrap,
    uint32_t anisotropy,
    WGPUBindGroupEntry *out);

/** Write the entries of the group of a blend.
 *
 * @param gpu The backend
 * @param g The blend group, with its arrays and uniforms
 * @param heights View bound at BOX_GPU_BLEND_HEIGHTS
 * @param out Receives BOX_GPU_BLEND_ENTRIES entries
 * @return The number of entries
 */
int32_t box_gpu_blend_entries(
    box_gpu_t *gpu,
    const box_gpu_blend_group_t *g,
    WGPUTextureView heights,
    WGPUBindGroupEntry *out);

/** Queue the textures a new bind group binds in a color layer whose levels average stored values.
 *
 * @param gpu The backend
 * @param textures Texture handles of the layers, 0 for the default
 */
void box_gpu_material_mips(
    box_gpu_t *gpu,
    const uint32_t *textures);

/** Get the view a layer of a material group binds: the texture of its handle or the default.
 *
 * @param gpu The backend
 * @param handle Texture handle, 0 for the default
 * @param slot The layer, BOX_RENDER_TEXTURE_SLOTS for the foam texture
 * @return The view
 */
WGPUTextureView box_gpu_material_view(
    box_gpu_t *gpu,
    uint32_t handle,
    int32_t slot);

/** Get a texture a blend samples: an image of the backend, not the image of a target.
 *
 * @param gpu The backend
 * @param handle Texture handle, 0 for none
 * @return The texture, NULL for none
 */
box_gpu_texture_t* box_gpu_blend_source(
    box_gpu_t *gpu,
    uint32_t handle);

/** Get the view of the mask a blend group binds: the mask atlas of the grid mesh of a terrain
 * blend, the image of the mask, or white.
 *
 * @param gpu The backend
 * @param blend The blend record
 * @return The view
 */
WGPUTextureView box_gpu_blend_mask_view(
    box_gpu_t *gpu,
    const box_render_texture_blend_t *blend);

/** Get the serial of the image a blend samples through a handle.
 *
 * @param gpu The backend
 * @param handle Texture handle, 0 for none
 * @return The serial, 0 for none
 */
uint32_t box_gpu_blend_serial(
    box_gpu_t *gpu,
    uint32_t handle);

/** Get the generation of the texture a blend samples through a handle.
 *
 * @param gpu The backend
 * @param handle Texture handle, 0 for none
 * @return The generation, 0 for none
 */
uint32_t box_gpu_blend_generation(
    box_gpu_t *gpu,
    uint32_t handle);

/** Build the slices of the arrays a group binds again whose source image changed, which leaves
 * the bind groups of the arrays as they are unless an array is made again.
 *
 * @param gpu The backend
 */
void box_gpu_blend_arrays_refresh(
    box_gpu_t *gpu);

/** Release the arrays no group binds and no batch of the packet drew with.
 *
 * @param gpu The backend
 */
void box_gpu_blend_arrays_sweep(
    box_gpu_t *gpu);

/** Release every array and the lookup of the arrays.
 *
 * @param gpu The backend
 */
void box_gpu_blend_arrays_fini(
    box_gpu_t *gpu);

/** Get a texture array of the blends and layers, created on first use and built again when an
 * image of one of its sources changed.
 *
 * @param gpu The backend
 * @param map BOX_RENDER_BLEND_ALBEDO, _ORM, _NORMAL, _HEIGHT or BOX_GPU_LAYER_MAP
 * @param in Texture handle of each slice, 0 for the default; a target is the default
 * @param count Slices, 1 to BOX_GPU_ARRAY_SLICES
 * @param quality Largest dimension of a slice
 * @param flat Slices whose default is a flat normal, bit per slice
 * @return The array
 */
box_gpu_blend_array_t* box_gpu_array_get(
    box_gpu_t *gpu,
    uint32_t map,
    const uint32_t *in,
    uint32_t count,
    uint32_t quality,
    uint64_t flat);

/** Get the blend group of the binding of a TextureBlend batch, checked once per packet.
 *
 * @param gpu The backend
 * @param packet The packet of the batch
 * @param b The batch, box_gpu_texture_blends
 * @return The blend group
 */
box_gpu_blend_group_t* box_gpu_blend_group_get(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b);

/** Make the bind group of a blend group again within a packet, after its material cache made a
 * texture again, so the draws that follow and the layers groups that extend it bind the new one.
 *
 * @param gpu The backend
 * @param g The blend group, bound before
 */
void box_gpu_blend_group_rebind(
    box_gpu_t *gpu,
    box_gpu_blend_group_t *g);

/** Get the layers group of the binding of a TextureLayers batch. Once per packet, when the
 * binding, a texture, its blend group or buffers changed, it checks its array and the blend
 * group or images of the binding, and binds them again when one changed.
 *
 * The array holds the albedo, ORM, normal and mask of each layer, after the heights of the
 * layers of a TextureBlend, whose blend group lends the rest of its entries.
 *
 * @param gpu The backend
 * @param packet The packet of the batch
 * @param b The batch, box_gpu_layered
 * @return The bind group
 */
WGPUBindGroup box_gpu_layer_group(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b);

/** Count the mip levels of a full chain.
 *
 * @param width Width of the first level
 * @param height Height of the first level
 * @return The number of levels down to one pixel
 */
uint32_t box_gpu_mip_count(
    uint32_t width,
    uint32_t height);

/** Record a pass that renders a view into another through the blit pipeline: a full screen
 * triangle that samples the source with the linear sampler of the blit.
 *
 * @param gpu The backend
 * @param encoder The encoder the pass is recorded in
 * @param pipeline The blit pipeline of the format of the destination
 * @param src The view sampled
 * @param dst The view rendered into, one level of one layer
 */
void box_gpu_texture_blit(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    WGPURenderPipeline pipeline,
    WGPUTextureView src,
    WGPUTextureView dst);

/** Make the bind group of the blit pipeline that samples a view.
 *
 * @param gpu The backend
 * @param src The view sampled
 * @return The group
 */
WGPUBindGroup box_gpu_texture_blit_group(
    box_gpu_t *gpu,
    WGPUTextureView src);

/** Test whether a texture can be sampled with filtering, which a float32 texture of a texture
 * graph (GraphFloat, GraphFloat4) can not on the web.
 *
 * @param tex The texture
 * @return True when it is filterable
 */
bool box_gpu_texture_filterable(
    const box_gpu_texture_t *tex);

/** Create the caches of the texture arrays and layer buffers of the backend.
 *
 * @param gpu The backend
 */
void box_gpu_blends_init(
    box_gpu_t *gpu);

/** Release the texture arrays and the caches that hold them, after the bindings.
 *
 * @param gpu The backend
 */
void box_gpu_blends_fini(
    box_gpu_t *gpu);

/** Make the bind groups and texture arrays of the TextureBlend batches of a packet, after the
 * mip chains of the frame, and release those no batch of the packet draws with.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_blends_prepare(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Release the texture of a blend array.
 *
 * @param gpu The backend
 * @param a The array
 */
void box_gpu_blend_array_release(
    box_gpu_t *gpu,
    box_gpu_blend_array_t *a);

/** Get the format of the arrays of a map of the palettes compressed with a codec.
 *
 * @param codec BOX_RENDER_CODEC_BC or BOX_RENDER_CODEC_ASTC
 * @param map BOX_RENDER_BLEND_ALBEDO, BOX_GPU_PALETTE_ORMH or BOX_GPU_PALETTE_NORMAL
 * @return The format, Undefined for another codec
 */
WGPUTextureFormat box_gpu_palette_format(
    uint32_t codec,
    uint32_t map);

/** Get the encode pipeline of a map of a palette compressed with a codec, which reads the
 * texture of binding 0 of encode_layout and writes a block per fragment.
 *
 * @param gpu The backend
 * @param codec BOX_RENDER_CODEC_BC or BOX_RENDER_CODEC_ASTC
 * @param map BOX_RENDER_BLEND_ALBEDO, BOX_GPU_PALETTE_ORMH or BOX_GPU_PALETTE_NORMAL
 * @return The pipeline, NULL while the shader or the pipeline does not exist
 */
WGPURenderPipeline box_gpu_palette_encoder(
    box_gpu_t *gpu,
    uint32_t codec,
    uint32_t map);

/** Get the pipeline that decodes a level of a slice of a palette array into RGBA32Float as the
 * shaders sample it, for tests.
 *
 * @param gpu The backend
 * @return The pipeline, NULL while it does not exist
 */
WGPURenderPipeline box_gpu_palette_decoder(
    box_gpu_t *gpu);

/** Get the array of one map of the palette of a terrain blend, created on first use and built
 * again when an image of one of its sources changed.
 *
 * @param gpu The backend
 * @param r The blend, with palette set
 * @param map BOX_RENDER_BLEND_ALBEDO, BOX_GPU_PALETTE_ORMH or BOX_GPU_PALETTE_NORMAL
 * @return The array
 */
box_gpu_blend_array_t* box_gpu_palette_array(
    box_gpu_t *gpu,
    const box_render_texture_blend_t *r,
    uint32_t map);

/** Get the array of one map of the layers of a blend, created on first use and built again
 * when an image of one of its sources changed.
 *
 * @param gpu The backend
 * @param r The blend
 * @param map BOX_RENDER_BLEND_ALBEDO, _ORM, _NORMAL or _HEIGHT
 * @return The array
 */
box_gpu_blend_array_t* box_gpu_blend_array(
    box_gpu_t *gpu,
    const box_render_texture_blend_t *r,
    uint32_t map);

#endif

#endif
