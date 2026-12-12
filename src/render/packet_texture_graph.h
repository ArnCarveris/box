/**
 * @file render/packet_texture_graph.h
 * @brief Packet records of the texture graphs, the texture node kinds and the texture blends and
 * layers.
 */

#ifndef BOX_RENDER_PACKET_TEXTURE_GRAPH_H
#define BOX_RENDER_PACKET_TEXTURE_GRAPH_H

#include "render_packet.h"

/** Widest blend band at the edge of a cascade, a fraction of its half extent */
#define BOX_RENDER_SHADOW_BLEND_MAX (0.5f)

/** Layers of a TextureBlend */
#define BOX_RENDER_BLEND_LAYERS (4)

/** Slices of the texture arrays of a blend: the layers of a TextureBlend, the kinds of a
 * TileTerrain or the palette of a Terrain with a biome (BOX_TERRAIN_MATERIALS) */
#define BOX_RENDER_BLEND_SLICES (64)

/** Maps each layer of a TextureBlend samples: albedo, ORM and normal */
#define BOX_RENDER_BLEND_MAPS (3)

/** Map of a layer of a TextureBlend: albedo, display encoded */
#define BOX_RENDER_BLEND_ALBEDO (0)

/** Map of a layer of a TextureBlend: occlusion, roughness and metallic, stored */
#define BOX_RENDER_BLEND_ORM (1)

/** Map of a layer of a TextureBlend: tangent space normal, stored */
#define BOX_RENDER_BLEND_NORMAL (2)

/** Map of a layer of a TextureBlend: height in red, stored, sampled only with a contrast above 0,
 * after the maps every blend samples */
#define BOX_RENDER_BLEND_HEIGHT (3)

/** Textures of each layer of a TextureBlend in its record: the maps and the height */
#define BOX_RENDER_BLEND_SOURCES (BOX_RENDER_BLEND_MAPS + 1)

/** Maps each layer of a TextureLayers samples, consecutive slices of its texture array: the
 * albedo (display encoded, stored as such), the ORM, the normal and the mask, stored */
#define BOX_RENDER_LAYER_MAPS (4)

/** Map of a layer of a TextureLayers: albedo, display encoded */
#define BOX_RENDER_LAYER_ALBEDO (0)

/** Map of a layer of a TextureLayers: occlusion, roughness and metallic, stored */
#define BOX_RENDER_LAYER_ORM (1)

/** Map of a layer of a TextureLayers: tangent space normal, stored */
#define BOX_RENDER_LAYER_NORMAL (2)

/** Map of a layer of a TextureLayers: the coverage mask in red, stored */
#define BOX_RENDER_LAYER_MASK (3)

/** Flags of box_render_texture_layer_t: the layer has an albedo, ORM, normal or mask texture
 * entity, and it maps with the UVs of the mesh instead of the world position */
#define BOX_RENDER_LAYER_HAS_ALBEDO (1u)

/** Repeats of the texture of a world mapped layer over which the random offsets and rotations
 * of its tiles repeat, LAYER_PERIOD of mesh_layers.wgsl */
#define BOX_RENDER_LAYER_PERIOD (64)

/** Description of a BOX_RENDER_TEXTURE_NODE_KIND create, followed by the name of its WGSL
 * function and its WGSL source, each null terminated; its handle is its TextureNodeKind.id.
 *
 * Kinds are sent before the graphs that use them, and again to a restarted backend.
 */
typedef struct box_render_texture_node_kind_t {
    uint32_t output;            /**< TextureValueType of the value of a node */
    uint32_t input_count;       /**< Inputs of a node */
    uint32_t input_types[BOX_TEXTURE_NODE_INPUTS]; /**< TextureValueType of each input */
    uint32_t coords_inputs;     /**< Bit j: input j without a node is the domain coordinates */
    uint32_t param_size;        /**< Bytes of the parameters of a node, a multiple of 16 */
    uint32_t flags;             /**< BOX_TEXTURE_NODE_NEIGHBOURHOOD, _ANIMATED, _TIME_SCALE,
                                 *   _PLANE, _SAMPLES */
    uint32_t passes;            /**< Passes of the function, from 1 */
    uint32_t function_size;     /**< Bytes of the function name, its terminator included */
    uint32_t source_size;       /**< Bytes of the source, its terminator included */
} box_render_texture_node_kind_t;

/** A node of a compiled texture graph, which comes after the nodes of its inputs */
typedef struct box_render_texture_graph_node_t {
    uint32_t kind;              /**< Id of its BOX_RENDER_TEXTURE_NODE_KIND */
    uint32_t output;            /**< TextureValueType of its value */
    int32_t inputs[BOX_TEXTURE_NODE_INPUTS]; /**< Index of the node of each input, -1 for the
                                 *   constant of the input in its parameters */
    uint32_t params;            /**< Offset of its bytes in the parameter block: the parameters
                                 *   of its kind, then a vec4 per input, the constant of an
                                 *   input without a node (zero without one) */
    uint32_t param_size;        /**< Bytes of the node in the parameter block */
    int32_t texture;            /**< Index of the texture a node of a sampling kind samples in
                                 *   the textures of the graph, -1 for none */
    uint32_t window;            /**< Offset of the window elements of a node of a kind with a
                                 *   window function on DomainWorld in the parameter block,
                                 *   after the bytes of every node; 0 for none */
} box_render_texture_graph_node_t;

/** Flag of a texture of a compiled texture graph whose color channels read as stored, not
 * decoded from display encoding */
#define BOX_RENDER_TEXTURE_GRAPH_LINEAR (1u << 0)

/** A texture a compiled texture graph samples. Which image it is does not belong to the
 * structure of the graph, so another one only changes the bindings of its stages. */
typedef struct box_render_texture_graph_texture_t {
    uint32_t handle;            /**< Texture handle of the image, BOX_RENDER_TEXTURE_TARGET with
                                 *   a target handle for the image of a surface, 0 for none */
    uint32_t flags;             /**< BOX_RENDER_TEXTURE_GRAPH_LINEAR */
} box_render_texture_graph_texture_t;

/** Description of a BOX_RENDER_TEXTURE_GRAPH create, followed by node_count nodes in
 * topological order, the output last, then param_size bytes of parameters, then texture_count
 * textures.
 *
 * The handle is the texture handle the image goes to. A change of the parameters only keeps
 * structure_hash, so the backend keeps the pipeline it evaluates the graph with.
 */
typedef struct box_render_texture_graph_t {
    uint32_t width;             /**< Width of the image */
    uint32_t height;            /**< Height of the image */
    uint32_t domain;            /**< TextureGraphDomain of the coordinates */
    uint32_t format;            /**< TextureGraphFormat of the image */
    uint32_t node_count;        /**< Nodes after the description */
    uint32_t param_size;        /**< Parameter bytes after the nodes */
    uint64_t structure_hash;    /**< Hash of the kinds and edges of the nodes */
    uint64_t param_hash;        /**< Hash of the parameter bytes */
    uint32_t serial;            /**< Graphs sent for the texture, which the outcome of the
                                 *   evaluation names (box_render_texture_graph_result_t) */
    float rate;                 /**< Updates per second of an animated graph, 0 for every
                                 *   frame (TextureGraph.rate) */
    uint32_t texture_count;     /**< Textures after the parameters */
    uint32_t interpolate;       /**< 1 to crossfade keyframes of an animated graph with a rate
                                 *   (TextureGraph.interpolate) */
    float priority;             /**< Order in which a frame that spreads its evaluations
                                 *   evaluates the graphs out of date, higher first
                                 *   (TextureGraph.priority) */
    float region[4];            /**< Longitude start and end, latitude start and end of the
                                 *   image on the sphere in radians, resolved (whole sphere
                                 *   (0, 2 pi, -pi / 2, pi / 2) by default), 0 on the plane */
    double origin[2];           /**< World x and z of the first texel on DomainWorld, 0 else */
    float spacing[2];           /**< Meters between neighbouring texels along x and z on
                                 *   DomainWorld, 0 else */
    uint32_t apron;             /**< Texels the stages before the output grow the image by on
                                 *   each side on DomainWorld for the reach of the neighbourhood
                                 *   nodes, 0 else */
} box_render_texture_graph_t;

/** Get the nodes of a compiled texture graph.
 *
 * @param graph The description
 * @return Its node_count nodes
 */
static inline const box_render_texture_graph_node_t* box_render_texture_graph_nodes(
    const box_render_texture_graph_t *graph)
{
    return (const box_render_texture_graph_node_t*)(graph + 1);
}

/** Get the parameter bytes of a compiled texture graph.
 *
 * @param graph The description
 * @return Its param_size bytes
 */
static inline const uint8_t* box_render_texture_graph_params(
    const box_render_texture_graph_t *graph)
{
    return (const uint8_t*)(box_render_texture_graph_nodes(graph) + graph->node_count);
}

/** Get the textures a compiled texture graph samples.
 *
 * @param graph The description
 * @return Its texture_count textures
 */
static inline const box_render_texture_graph_texture_t* box_render_texture_graph_textures(
    const box_render_texture_graph_t *graph)
{
    return (const box_render_texture_graph_texture_t*)(box_render_texture_graph_params(graph) +
        graph->param_size);
}

/** Get the name of the WGSL function of a node kind.
 *
 * @param kind The description
 * @return The null terminated name
 */
static inline const char* box_render_texture_node_kind_function(
    const box_render_texture_node_kind_t *kind)
{
    return (const char*)(kind + 1);
}

/** Get the WGSL source of a node kind.
 *
 * @param kind The description
 * @return The null terminated source
 */
static inline const char* box_render_texture_node_kind_source(
    const box_render_texture_node_kind_t *kind)
{
    return box_render_texture_node_kind_function(kind) + kind->function_size;
}

/** A material of the palette of a Terrain projects on the steep axes too */
#define BOX_RENDER_MATERIAL_TRIPLANAR (1u)

/** A material of the palette of a Terrain has an ORM image */
#define BOX_RENDER_MATERIAL_ORM (2u)

/** A material of the palette of a Terrain has a normal image */
#define BOX_RENDER_MATERIAL_NORMAL (4u)

/** A material of the palette of a Terrain has a height image, else it is flat at 0.5 */
#define BOX_RENDER_MATERIAL_HEIGHT (8u)

/** A TerrainMaterial of the palette of a Terrain as the terrain shader reads it, 32 bytes */
typedef struct box_render_terrain_material_t {
    float scale;        /**< Repeats per meter, one over TerrainMaterial.size */
    float sharpness;    /**< TerrainMaterial.sharpness, 0 or more */
    float height_bias;  /**< TerrainMaterial.height_bias, -1..1 */
    float macro;        /**< Patches of the macro variation per meter */
    uint32_t flags;     /**< BOX_RENDER_MATERIAL_* */
    uint32_t variation; /**< Tiling, rotation and macro of its TextureVariation, unorm8 each */
    uint32_t pad[2];    /**< Zero; the backend puts the bits of the share of the density of the
                         *   far field of the Grass on the terrain in pad[0] */
} box_render_terrain_material_t;

/** TextureBlend (MeshShader.texture_blend, Scene.terrain.texture_blend): the shader samples the
 * layers of a TextureBlend in place of the PbrTextures (BOX_TEXTURE_BLEND) */
#define BOX_RENDER_FEATURE_TEXTURE_BLEND (1u << 13)

/** Texture layers (MeshShader.texture_layers, Scene.terrain.texture_layers): the batches of the
 * shapes with TextureLayers (box_render_batch_t.texture_layers) draw with a shader that applies
 * them (BOX_TEXTURE_LAYERS) and their own bind group layouts */
#define BOX_RENDER_FEATURE_TEXTURE_LAYERS (1u << 23)

/** The textures and transforms of a TextureBlend or a TileTerrain as a batch draws them, in the
 * binding of a batch with texture_blend.
 *
 * The backend blits the textures of each map into a texture array with a slice per layer, shared
 * by every batch with the same sources, and binds it with the mask, textures[1] and transforms.
 *
 * The heights make a fourth array only with a contrast above 0 and a height on a layer. A
 * TileTerrain has tiles set, its grid as the mask and an atlas per kind in each layer. */
typedef struct box_render_texture_blend_t {
    uint32_t mask;      /**< Texture handle of the mask, 0 while it is not loaded */
    uint32_t layers[BOX_RENDER_BLEND_SLICES][BOX_RENDER_BLEND_SOURCES]; /**< Texture handles
                         *   of the albedo, ORM, normal and height of each layer, 0 for the
                         *   default; the heights are 0 with a contrast of 0 */
    float transforms[BOX_RENDER_BLEND_LAYERS][4]; /**< TextureTransform of each layer: u scale,
                         *   v scale, u offset, v offset */
    uint32_t count;     /**< Layers up to the last one with an entity, at least 1: the slices of
                         *   the arrays */
    uint32_t quality;   /**< Largest dimension of a slice, the texture quality of the surfaces */
    float contrast;     /**< TextureBlend.contrast, 0 for the linear blend without heights */
    float variation;    /**< TextureBlend.variation, 0 for none */
    uint32_t strata;    /**< TextureBlend.strata, one plus the layer, 0 for none */
    float strata_fold;  /**< TextureBlend.strata_fold, 0 for none */
    float strata_tint;  /**< TextureBlend.strata_tint, 0..1 */
    uint32_t tiles;    /**< 1 for a TileTerrain, whose mask is its grid of kind indices */
    float tiling[BOX_RENDER_BLEND_SLICES][2]; /**< TextureVariation tiling and rotation of each
                         *   kind of a TileTerrain on a Terrain, 0..1, else 0 */
    float macro[2];     /**< TextureVariation macro of a TileTerrain on a Terrain, 0..1, and its
                         *   patches per tile of the TileTerrain, else 0 */
    uint32_t terrain;   /**< Handle of the grid mesh of the tiles of a Terrain with masks, whose
                         *   mask is the mask atlas of the mesh, else 0 */
    uint32_t palette;   /**< 1 for the palette of a Terrain with a biome: a slice per material
                         *   with its height in the ORM, read at the slices the tiles hold */
    box_render_terrain_material_t materials[BOX_RENDER_BLEND_SLICES]; /**< The material of each
                         *   slice of a palette, else zero */
} box_render_texture_blend_t;

/** The values of one TextureLayer as the mesh shaders read them (TextureLayer of
 * mesh_layers.wgsl), the uniform buffer of its layer entity. 144 bytes. */
typedef struct box_render_texture_layer_t {
    float color[4];         /**< Linear albedo constant (Rgb), then the amount clamped to 0..1;
                             *   0 does nothing */
    float direction[4];     /**< Unit world direction, then the facing, 0..1 */
    float coverage[4];      /**< Cavity -1..1, edge width (one over the contrast), normal 0..1
                             *   and porosity 0..1 */
    float material[4];      /**< Roughness and metallic constants (PbrMaterial), then the world
                             *   units of one repeat (TextureMapping.size) and the triplanar
                             *   blend, 0..1 */
    float transform[4];     /**< TextureTransform scale u, v and offset u, v, the offset with
                             *   the wrapped offset of its TextureScroll */
    uint32_t modes[4];      /**< TextureLayerBlend of the albedo, roughness, metallic and
                             *   occlusion */
    uint32_t flags[4];      /**< BOX_RENDER_LAYER_HAS_*, _UV, _REPEAT, _GROUND, _WINDOW, then
                             *   the local altitude (above ground with _GROUND), altitude_fade
                             *   (0 none, < 0 below) as f32 bits, origin repeats mod PERIOD */
    float origin[4];        /**< Wrapped offset of the world projection for the render
                             *   origin (box_render_origin_mapping); 0 with
                             *   BOX_RENDER_LAYER_UV */
    float window[4];        /**< With BOX_RENDER_LAYER_WINDOW the factors and offsets of the
                             *   local x and z that give the UVs of the mask in the window of
                             *   its TextureGraph on DomainWorld */
} box_render_texture_layer_t;

/** The layers of a TextureLayers as a batch draws them, in the binding of a batch with
 * texture_layers.
 *
 * The backend keeps a uniform buffer per layer entity, written when its values change, which
 * every batch with the layer binds, and blits the maps of the layers into one texture array:
 * slice BOX_RENDER_LAYER_MAPS * layer + map, after the heights of a TextureBlend. */
typedef struct box_render_texture_layers_t {
    ecs_entity_t entities[BOX_RENDER_LAYERS]; /**< Layer entity of each slot, which keys its
                             *   buffer, 0 for a slot that does nothing */
    box_render_texture_layer_t values[BOX_RENDER_LAYERS]; /**< Values of each slot, zero for a
                             *   slot without an entity */
    uint32_t maps[BOX_RENDER_LAYERS][BOX_RENDER_LAYER_MAPS]; /**< Texture handles of the albedo,
                             *   ORM, normal and mask of each slot, 0 for the default (white, a
                             *   flat normal) */
    uint32_t count;         /**< Slots up to the last one with an entity, at least 1 */
    uint32_t quality;       /**< Largest dimension of a slice, the texture quality */
} box_render_texture_layers_t;

/** Description of a BOX_RENDER_BINDING: what the batches whose binding is its handle bind
 * (box_render_batch_t.binding). The main thread makes one per distinct set of textures, foam,
 * wrap, TextureBlend owner and layer entities, updates it when its TextureBlend or layers change
 * and destroys it when no batch holds it any more */
typedef struct box_render_binding_t {
    uint32_t textures[BOX_RENDER_TEXTURE_SLOTS]; /**< Texture handles of the layers, 0 for none */
    uint32_t foam;           /**< Texture handle of the foam texture of a water batch, 0 for none
                              *   and for any other batch */
    uint32_t height;         /**< Texture handle of the height map of a parallax batch, 0 for
                              *   none and for any other batch */
    uint32_t wrap;           /**< TextureWrap of the sampler */
    bool texture_blend;      /**< blend holds the TextureBlend of the batches */
    bool texture_layers;     /**< layers holds the TextureLayers of the batches */
    box_render_texture_blend_t blend; /**< Their TextureBlend, zero without one */
    box_render_texture_layers_t layers; /**< Their TextureLayers, zero without them */
} box_render_binding_t;

#endif
