/**
 * @file texture/texture.h
 * @brief Registry of the loaded textures, shared by box.texture and the render extract.
 *
 * box.texture decodes or generates images on the job system into the registry; box.render sends the
 * decoded pixels to the backend and resolves texture entities to backend handles.
 */

#ifndef BOX_TEXTURE_INTERNAL_H
#define BOX_TEXTURE_INTERNAL_H

#include <box.h>
#include "../jobs/jobs.h"
#include "../graph/graph.h"

/** Largest dimension of a texture when no surface sets a texture quality */
#define BOX_TEXTURE_QUALITY_DEFAULT (4096)

/** Seconds a headless frame waits at most for the texture loads in flight */
#define BOX_TEXTURE_HEADLESS_WAIT (10.0)

/** Most colors of a TexPalette and of the palette of a TextureGen */
#define BOX_TEXTURE_PALETTE_COLORS (256)

/** A texture entity with a TexturePath, a TextureGen or a TextureGraph */
typedef struct box_texture_t {
    ecs_entity_t entity;    /**< The texture entity */
    uint32_t handle;        /**< Backend handle, 0 before the first image was sent */
    uint8_t *pixels;        /**< RGBA8 rows of the image, or R8 rows of a single channel one,
                             *   kept after it was sent so a restarted backend gets it again in
                             *   its first packet */
    int32_t width;          /**< Width of the current image */
    int32_t height;         /**< Height of the current image */
    bool single_channel;    /**< The current image has one R8 channel per pixel */
    uint32_t revision;      /**< Images sent to a backend, so a user of the image sees when it
                             *   changed under the same handle */
    bool sent;              /**< The current backend has the image under handle */
    bool queued;            /**< The entity is in the list of textures to send */
    uint32_t request;       /**< Serial of the newest load of the entity: an image of a
                             *   generation for an older one is dropped */
    struct box_texture_graph_t *graph; /**< Last graph its TextureGraph compiled to, NULL
                             *   before the first build that succeeded */
    ecs_vec_t reached;      /**< ecs_entity_t, the entities the last build of its TextureGraph
                             *   reached, whose changes build it again */
    bool (*defer_refresh)(const ecs_world_t*, ecs_entity_t); /**< Check whether the owner will
                                 *   refresh this graph */
    bool graph_dirty;       /**< Its TextureGraph builds at the next graph build */
    bool graph_waiting;     /**< The last build waited for a node without a node component,
                             *   the next build fails it unless the node got one */
    bool graph_queued;      /**< The entity is in the list of graphs to send */
    bool graph_sent;        /**< The current backend has the graph under handle */
    uint32_t graph_serial;  /**< Graphs taken for the backend, the serial of the last one */
    bool graph_pending;     /**< The backend evaluates the graphs, and the outcome of the graph
                             *   of graph_serial did not arrive: Texture and TextureStatus wait
                             *   for it */
    bool graph_listed;      /**< The entity is in the list of graphs to build */
    uint32_t graph_pass;    /**< Graph build pass that last took the entity */
    bool graph_sampling;    /**< The entity is in the list of graphs that sample textures */
    bool graph_awaited;     /**< The GPU backend got the graph of graph_serial and its outcome did
                             *   not arrive, counted in the registry */
    uint32_t graph_outcome; /**< Serial of the last graph whose outcome the current backend
                             *   reported, 0 for none: it reports a serial once */
    bool base_only;             /**< Whether to generate only the base mip */
    bool graph_cached;      /**< The image of its graph was read from the file of the graph and
                             *   sent as pixels in the format of the graph: the backend does
                             *   not have the graph */
    struct box_texture_cache_entry_t *cache; /**< File of the image of its graph, NULL when
                             *   the image of the graph is not kept in a file */
} box_texture_t;

/** Prepare a texture graph program without evaluating its output.
 *
 * @param world The world
 * @param desc Texture graph description
 */
void box_texture_graph_prepare(
    ecs_world_t *world,
    const TextureGraph *desc);

/** A node of a graph as the CPU function of its kind sees it: whole images of double values,
 * row by row, a Scalar with one value per texel and a Vector with four */
typedef struct box_texture_cpu_node_t {
    int32_t offset;             /**< Offset of the node data in the program */
    int32_t width;              /**< Width of the image */
    int32_t height;             /**< Height of the image */
    const uint8_t *params;      /**< Parameter bytes of the node */
    int32_t param_size;         /**< Bytes of the parameters of its kind before the constants of
                                 *   its inputs */
    const double *inputs[BOX_TEXTURE_NODE_INPUTS]; /**< Value of the node of each input, NULL
                                 *   for the constant of the input in params */
    int32_t channels[BOX_TEXTURE_NODE_INPUTS]; /**< Values per texel of each input node, 1 for
                                 *   a Scalar and 4 for a Vector */
    double *out;                /**< Receives the value of the node */
    int32_t out_channels;       /**< Values per texel of out */
} box_texture_cpu_node_t;

/** Evaluate a node over the whole image on the CPU, in double precision.
 *
 * @param node The node, its inputs and its output
 * @return Why it cannot be evaluated, freed with ecs_os_free, NULL on success
 */
typedef char* (*box_texture_node_cpu_t)(
    const box_texture_cpu_node_t *node);

/** A node kind of the registry, see box_texture_node_register */
typedef struct box_texture_node_kind_t {
    int32_t id;                 /**< Id of the kind, from 1 */
    ecs_entity_t component;     /**< Component of its nodes */
    TextureValueType output;    /**< Type of its value, TexAny when it follows the inputs */
    box_texture_node_type_t output_type; /**< Type of a node when output is TexAny, NULL for
                                          *   the default */
    int32_t input_count;        /**< Inputs in inputs */
    box_texture_node_input_t inputs[BOX_TEXTURE_NODE_INPUTS]; /**< Inputs, names owned */
    int32_t param_count;        /**< Parameters in params */
    box_texture_node_param_t params[BOX_TEXTURE_NODE_PARAMS]; /**< Parameters, names owned */
    int32_t param_offsets[BOX_TEXTURE_NODE_PARAMS]; /**< Offset of each parameter in the
                                 *   parameter bytes of a node */
    box_texture_node_array_t array; /**< Array parameter, name owned, NULL for none */
    int32_t array_header;       /**< Offset of the header of the array in the parameters */
    int32_t param_size;         /**< Bytes of the parameters with the header of the array, a
                                 *   multiple of 16 */
    int32_t types_offset;       /**< Offset of the types word of the inputs in the parameter
                                 *   bytes of a node, -1 without a TexAny input */
    int32_t node_size;          /**< Size of the node data in bytes */
    char *function;             /**< Name of the WGSL function */
    char *source;               /**< WGSL source of the function, NULL until file is read */
    char *file;                 /**< WGSL file of the function, NULL when source was given */
    uint32_t flags;             /**< BOX_TEXTURE_NODE_NEIGHBOURHOOD, BOX_TEXTURE_NODE_ANIMATED,
                                 *   BOX_TEXTURE_NODE_TIME_SCALE, BOX_TEXTURE_NODE_PLANE,
                                 *   BOX_TEXTURE_NODE_SAMPLES */
    int32_t passes;             /**< Passes of the function, from 1 */
    char *texture;              /**< Member of the texture entity a node samples, NULL for
                                 *   none */
    ecs_size_t texture_offset;  /**< Offset of that member */
    char *linear;               /**< Member that reads the texture as stored, NULL for none */
    ecs_size_t linear_offset;   /**< Offset of that member */
    box_texture_node_window_t window; /**< Writes the window elements of a node, NULL for none */
    int32_t window_size;        /**< vec4 elements window writes */
    box_texture_node_reach_t reach; /**< Reach of a node on DomainWorld, NULL for one texel per
                                 *   pass */
    box_texture_node_cpu_t cpu; /**< Evaluates a node on the CPU, NULL for a kind the CPU does
                                 *   not evaluate */
    bool sent;                  /**< The current backend has the kind */
} box_texture_node_kind_t;

/** A node of a compiled graph */
typedef struct box_texture_graph_node_t {
    ecs_entity_t entity;        /**< The node entity */
    int32_t kind;               /**< Id of its kind */
    TextureValueType output;    /**< Type of its value */
    int32_t inputs[BOX_TEXTURE_NODE_INPUTS]; /**< Index of the earlier node of each input, -1
                                 *   for none: the constant in its parameters */
    int32_t params;             /**< Offset of its parameter bytes in the graph parameters */
    int32_t param_size;         /**< Its parameter bytes, the node_size of its kind */
    int32_t texture;            /**< Index of the texture it samples in the textures of the
                                 *   graph, -1 for none */
    int32_t window;             /**< Offset of its window elements in the graph parameters, after
                                 *   the parameters of every node, on DomainWorld for a kind with
                                 *   a window function; 0 for none */
    int32_t reach;              /**< Texels it reads its inputs away from a texel on DomainWorld,
                                 *   0 for a pointwise node */
    uint64_t param_hash;        /**< Hash of the node parameters */
} box_texture_graph_node_t;

/** A texture a compiled graph samples, one per node of a sampling kind */
typedef struct box_texture_graph_texture_t {
    ecs_entity_t entity;        /**< The texture entity */
    int32_t revision;           /**< Revision of its image when the graph was built, so a new
                                 *   image makes a new revision of a graph a CPU copy depends on */
    bool linear;                /**< Its color channels read as stored */
    uint32_t handle;            /**< Backend handle the graph was last sent with, 0 before */
} box_texture_graph_texture_t;

/** A TextureGraph compiled: the nodes from its output in topological order, the output last */
typedef struct box_texture_graph_t {
    int32_t width;              /**< Width of the image, capped */
    int32_t height;             /**< Height of the image, capped */
    TextureGraphDomain domain;  /**< Coordinates of the texels */
    float region[4];            /**< Longitude start and end, latitude start and end of the
                                 *   image on the sphere in radians, resolved: the whole sphere
                                 *   (0, 2 pi, -pi / 2, pi / 2) for equal ranges; 0 on the plane */
    double origin[2];           /**< World x and z of the first texel on DomainWorld, 0 else */
    float spacing[2];           /**< Meters between neighbouring texels along x and z on
                                 *   DomainWorld, 0 else */
    int32_t apron;              /**< Texels the window is grown by on each side on DomainWorld for
                                 *   the reach of its neighbourhood nodes, 0 else */
    TextureGraphFormat format;  /**< What the image stores */
    float rate;                 /**< Updates per second of an animated graph, 0 every frame */
    bool interpolate;           /**< Crossfade keys k / rate (TextureGraph.interpolate) */
    float priority;             /**< Order of evaluation, higher first (TextureGraph.priority) */
    int32_t node_count;        /**< Nodes in nodes */
    box_texture_graph_node_t *nodes; /**< The nodes, inputs first */
    int32_t param_size;         /**< Bytes in params */
    uint8_t *params;            /**< Parameter bytes of the nodes */
    int32_t texture_count;      /**< Textures in textures */
    box_texture_graph_texture_t *textures; /**< The textures its nodes sample, in node order */
    uint64_t structure_hash;    /**< Hash of the kinds and edges of the nodes */
    uint64_t param_hash;        /**< Hash of the parameter bytes */
} box_texture_graph_t;

/** The CPU copy of a texture entity with a TextureReadback and its readback in flight */
typedef struct box_texture_readback_t {
    ecs_entity_t entity;        /**< The texture entity */
    void *data;                 /**< Texels of the copy in format, owned, NULL for none */
    int32_t width;              /**< Width of the copy */
    int32_t height;             /**< Height of the copy */
    TextureReadbackFormat format; /**< Layout of the texels */
    uint32_t revision;          /**< Image revision of the copy, 0 for none */
    int32_t level;              /**< Mip level of the copy */
    uint32_t requested;         /**< Image revision last requested, 0 for none */
    int32_t requested_level;    /**< Mip level last requested */
    uint32_t ticket;            /**< Ticket of the readback in flight, 0 for none */
    double sent;                /**< World time the readback in flight was requested */
    bool failed;                /**< The last readback failed */
    TextureReadbackStatus status; /**< Last status written */
    bool status_written;        /**< status was written */
    bool listed;                /**< The entity is in the list of copies to update */
} box_texture_readback_t;

/** Registry entry of a texture entity, added with a TexturePath, TextureGen, TextureGraph or
 * TexturePixels. Removing it or deleting the entity releases the backend handle. */
typedef struct TextureEntry {
    box_texture_t *texture;     /**< The entry, owned */
} TextureEntry;

/** Component id of TextureEntry */
extern ECS_COMPONENT_DECLARE(TextureEntry);

/** CPU copy of a texture entity, added with a TextureReadback */
typedef struct TextureReadbackEntry {
    box_texture_readback_t *readback; /**< The copy, owned */
} TextureReadbackEntry;

/** Component id of TextureReadbackEntry */
extern ECS_COMPONENT_DECLARE(TextureReadbackEntry);

/** Main thread state of the textures of a world */
typedef struct box_textures_t {
    ecs_entity_t changed_node;  /**< Node whose change is being propagated */
    const double *changed_rects; /**< Affected rectangles in the graph domain */
    int32_t changed_count;      /**< Number of affected rectangles */
    ecs_world_t *world;         /**< The world of the registry */
    ecs_query_t *entries;       /**< Entities with a TextureEntry */
    ecs_vec_t queued;           /**< ecs_entity_t, textures with pixels to send */
    ecs_vec_t released;         /**< uint32_t, handles of removed textures to destroy */
    ecs_vec_t free_handles;     /**< uint32_t, handles to reuse */
    uint32_t next_handle;       /**< Next backend handle */
    int32_t quality;            /**< Largest dimension the current loads are capped to */
    box_job_group_t loads;      /**< Job group of the file decodes */
    box_job_group_t gens;       /**< Job group of the generations, sharing the requests of
                                 *   loads */
    ecs_query_t *surfaces;      /**< Entities with a Surface, whose changes compute quality
                                 *   and anisotropy again */
    uint32_t anisotropy;        /**< Anisotropic samples of the samplers, the most a surface
                                 *   asks for, 0 before the first computation */
    int32_t watch;              /**< Kind of the textures in the file watch */
    ecs_map_t gen_dirty;        /**< TextureGens set or removed since the last update, to the
                                 *   char* path of a deleted one or 0; the update generates them
                                 *   and their derived textures */
    ecs_query_t *gen_query;     /**< Entities with a TextureGen */
    box_graph_kinds_t node_kinds; /**< box_texture_node_kind_t, the node kinds */
    ecs_vec_t graph_programs;   /**< Compiled texture graph programs */
    ecs_vec_t graph_queued;     /**< ecs_entity_t, textures with a compiled graph to send */
    ecs_vec_t graph_released;   /**< uint32_t, handles of sent graphs to destroy */
    ecs_vec_t reload;           /**< ecs_entity_t, textures to load at the next graph build,
                                 *   once a component being removed is gone */
    uint32_t readback_ticket;   /**< Number of the next readback of a copy */
    uint32_t readback_serial;   /**< Bumped when the CPU copy of any texture is stored, cleared
                                 *   or freed, so its readers see when to read again */
    box_graph_reach_t reach;    /**< The entities the last graph builds reached, to the
                                 *   textures, which a change of the entity touches */
    ecs_vec_t graph_build;      /**< ecs_entity_t, textures whose graph is dirty or waits: the
                                 *   graphs the next graph build looks at */
    uint32_t graph_pass;        /**< Graph build passes run */
    ecs_vec_t graph_sampling;   /**< ecs_entity_t, textures whose compiled graph samples textures */
    uint32_t bind_serial;       /**< Bumped when a texture gets or loses its backend handle or its
                                 *   image is first sent or no longer is, so the graphs that
                                 *   sample textures and the draws check their handles again */
    ecs_map_t handles;          /**< Backend handle to the texture entity */
    int32_t graph_awaited;      /**< Textures whose graph_awaited is set: the outcomes of the
                                 *   backend are only taken while there are some */
    ecs_vec_t readback_dirty;   /**< ecs_entity_t, textures whose copy has to be looked at: its
                                 *   TextureReadback or image changed or its readback is in
                                 *   flight */
    int32_t previews;           /**< Entities with a TextureNodePreview */
    ecs_map_t cache_dirs;       /**< Script entity to the box_texture_cache_dir_t of its
                                 *   cache folder */
    ecs_map_t cache_written;    /**< Hash of the path of the image files written or being
                                 *   written */
    box_job_group_t cache_writes; /**< Job group of the writes of the image files */
    uint64_t cache_prelude;     /**< Hash of the shared code of the graph stages, 0 before it
                                 *   was read */
    uint32_t cache_ticket;      /**< Number of the next readback of an image to write */
} box_textures_t;

/** Singleton that holds the registry of a world */
typedef struct TextureRegistry {
    box_textures_t *textures;   /**< The registry */
} TextureRegistry;

/** Component id of TextureRegistry */
extern ECS_COMPONENT_DECLARE(TextureRegistry);

/** Image of a texture entity made by the engine, such as the grid of a TileTerrain, sent as it
 * is: no decode, scaling or file watch. A TexturePath or a TextureGen on the entity wins. */
typedef struct TexturePixels {
    int32_t width;          /**< Width in pixels */
    int32_t height;         /**< Height in pixels */
    bool single_channel;    /**< The rows hold one R8 byte per pixel, else RGBA8 */
    uint8_t *pixels;        /**< Rows of the image, the first row is the top, owned */
} TexturePixels;

/** Component id of TexturePixels */
extern ECS_COMPONENT_DECLARE(TexturePixels);

/** Node of a graph lowered from a TextureGen that tints a color by the palette color of a tone,
 * as GenAlbedo does: each display encoded channel of the color in 8 bits times the channel of
 * the palette color, in 8 bits. Evaluated on the CPU only. */
typedef struct TexPalette {
    ecs_entity_t color;     /**< Vector color node, 0 for color_value */
    ecs_entity_t tone;      /**< Scalar node of the tone level, tone / (tones - 1) as TexBlocks
                             *   gives it, 0 for tone_value */
    vec4 color_value;       /**< Linear color without a node */
    float tone_value;       /**< Tone level without a node */
    int32_t tones;          /**< Tones of the level, the tone is 0 with fewer than two */
    ecs_vec_t colors;       /**< rgb, display encoded color of a tone: colors[tone % count], the
                             *   color unchanged without colors */
} TexPalette;

/** Component id of TexPalette */
extern ECS_COMPONENT_DECLARE(TexPalette);

/** Node of a graph lowered from a TextureGen whose Scalar value is its input scaled to span 0..1
 * over the whole image, (input - min) / (max - min) in single precision, 0.5 where the input is
 * flat. Evaluated on the CPU only. */
typedef struct TexRescale {
    ecs_entity_t input;     /**< Scalar input node, 0 for input_value */
    float input_value;      /**< Value of input without a node */
} TexRescale;

/** Component id of TexRescale */
extern ECS_COMPONENT_DECLARE(TexRescale);

/** Node of a graph lowered from a TextureGen whose Scalar value is the noise of a GenNoise layer
 * of the same parameters, at the texels of the image. Evaluated on the CPU only. */
typedef struct TexTiledNoise {
    float frequency;        /**< As TextureGenLayer.frequency */
    int32_t octaves;        /**< As TextureGenLayer.octaves */
    float lacunarity;       /**< As TextureGenLayer.lacunarity */
    float gain;             /**< As TextureGenLayer.gain */
    int32_t seed;           /**< As TextureGen.seed */
    int32_t layer_seed;     /**< As TextureGenLayer.seed */
} TexTiledNoise;

/** Component id of TexTiledNoise */
extern ECS_COMPONENT_DECLARE(TexTiledNoise);

/** Node of a graph lowered from a TextureGen with the cells of a GenCells layer of the same
 * parameters at the texels of the image: (value, id, tone / (tones - 1), 0), as TexBlocks has
 * them. Evaluated on the CPU only. */
typedef struct TexTiledCells {
    int32_t count;          /**< As TextureGenLayer.count */
    float squash;           /**< As TextureGenLayer.squash */
    float edge;             /**< As TextureGenLayer.edge */
    TextureGenDistance distance; /**< As TextureGenLayer.distance */
    int32_t tones;          /**< As TextureGenLayer.tones */
    int32_t seed;           /**< As TextureGen.seed */
    int32_t layer_seed;     /**< As TextureGenLayer.seed */
} TexTiledCells;

/** Component id of TexTiledCells */
extern ECS_COMPONENT_DECLARE(TexTiledCells);

/** Register the node kinds of the graphs lowered from a TextureGen that the CPU evaluates only:
 * TexPalette, TexRescale, TexTiledNoise and TexTiledCells, and give TexBlocks its CPU function.
 *
 * @param world The world
 */
void box_texture_gen_kinds_register(
    ecs_world_t *world);

/** A decode that runs on a worker: what to load and what came out */
typedef struct box_texture_job_t {
    ecs_entity_t entity;        /**< Texture entity */
    char *path;                 /**< Image file */
    box_texture_graph_t *graph; /**< Graph TextureGens of one field lowered to, evaluated on
                                 *   the CPU instead of decoding a file, NULL for a decode;
                                 *   owned */
    struct box_texture_cpu_step_t *steps; /**< CPU function of each node of graph, owned */
    int32_t output_count;       /**< Images of graph, one per texture entity in entities */
    struct box_texture_cpu_output_t *outputs; /**< The node of each image of graph, receives
                                 *   its pixels, owned */
    ecs_entity_t *entities;     /**< Texture entity of each image of graph, owned */
    uint32_t *requests;         /**< box_texture_t.request of each of those entities when the
                                 *   job was made, owned */
    box_job_file_t file;        /**< The file the decode found */
    int32_t request_width;      /**< Requested width, 0 for the source width */
    int32_t request_height;     /**< Requested height, 0 for the source height */
    int32_t quality;            /**< Largest dimension of the result */
    bool linear;                /**< Encode the color channels of the result from linear light
                                 *   to sRGB (TexturePath.linear) */
    bool single_channel;        /**< Keep only the red channel of the result, as stored
                                 *   (TexturePath.single_channel) */
    uint8_t *pixels;            /**< RGBA8 rows of the result, R8 rows for a single channel
                                 *   one, NULL on failure */
    int32_t width;              /**< Width of the result */
    int32_t height;             /**< Height of the result */
    char *error;                /**< Why the decode or the evaluation failed, NULL on
                                 *   success */
    char **cache;               /**< The file that keeps each image of graph
                                 *   (TextureGraphFiles), NULL when they are not kept; owned */
    bool cached;                /**< The images of graph were read from their files */
} box_texture_job_t;

/** Create what the decodes of every world share, once per process on the main thread.
 */
void box_texture_decode_init(void);

/** Decode the image of a job into RGBA8 pixels, or R8 pixels of its red channel for a single
 * channel job, on a worker thread.
 *
 * @param job The job, receives the pixels or the error, and the file it found with its stamp
 */
void box_texture_decode(
    box_texture_job_t *job);

/** Keep the red channel of RGBA8 pixels, in place: pixel i becomes byte i.
 *
 * @param pixels The pixels, which receive count R8 values
 * @param count Number of pixels
 */
void box_texture_red_channel(
    uint8_t *pixels,
    int32_t count);

/** Encode the color channels of RGBA8 pixels from linear light to sRGB, keeping alpha.
 *
 * A channel c becomes round(255 * srgb(c / 255)), so decoding it from sRGB gives c / 255 back
 * within half a step of the encoded value.
 *
 * @param pixels The pixels, straight alpha
 * @param count Number of pixels
 */
void box_texture_encode_linear(
    uint8_t *pixels,
    int32_t count);

/** Decode an image file into linear float RGBA texels, on a worker thread.
 *
 * Radiance .hdr files keep their values; other formats are decoded from display encoding by
 * stb_image. An image wider than max_width is scaled down to it, keeping the aspect ratio.
 *
 * @param path The file, located as box_file_locate does
 * @param max_width Largest width of the result, 0 for no limit
 * @param width Receives the width
 * @param height Receives the height
 * @param error Receives why the decode failed, freed by the caller
 * @param file Receives the file that was found, NULL when none, freed by the caller; may be NULL
 * @param stamp Receives the stamp of that file taken before it was read, may be NULL
 * @return Four floats per texel row by row from the top, freed by the caller, NULL on failure
 */
float* box_texture_decode_float(
    const char *path,
    int32_t max_width,
    int32_t *width,
    int32_t *height,
    char **error,
    char **file,
    box_file_stamp_t *stamp);

/** Evaluate the graph of a job that TextureGens lowered to on a worker thread, or read its
 * images from their files when they are kept: RGBA8 pixels for GenAlbedo and GenNormal, R8
 * pixels for GenHeight.
 *
 * @param job The job, its outputs receive the pixels, or it receives the error
 */
void box_texture_generate(
    box_texture_job_t *job);

/** Check a TextureGen against the layers of its field before it is lowered.
 *
 * @param gen The TextureGen
 * @param field The TextureGen with the layers, gen or its source
 * @return Why it cannot be lowered, freed with ecs_os_free, NULL when it can
 */
char* box_texture_gen_check(
    const TextureGen *gen,
    const TextureGen *field);

/** Compile a field for CPU evaluation. Combine weighted pattern values, ids and tones by each layer
 * operation from zero and rescale the sum with TexRescale. Outputs share the height field, using a
 * tinted TexRamp for GenAlbedo and TexNormal for GenNormal.
 *
 * The graph gives the bytes the layers, ramp, palette and normal map of TextureGen describe.
 *
 * @param world The world
 * @param t The registry
 * @param field The TextureGen with the layers
 * @param gens The TextureGens whose layers are those of field, checked by
 * box_texture_gen_check
 * @param count Number of TextureGens
 * @param outputs Receives the node of the image of each TextureGen
 * @param error Receives why it cannot be lowered, freed with ecs_os_free, NULL on success
 * @return The compiled graph, owned by the caller, NULL on failure
 */
box_texture_graph_t* box_texture_gen_lower(
    ecs_world_t *world,
    box_textures_t *t,
    const TextureGen *field,
    const TextureGen *const *gens,
    int32_t count,
    int32_t *outputs,
    char **error);

/** Fill the raw value, id and tone of one layer, before its amount, for every pixel.
 *
 * @param layer The layer
 * @param seed Seed of its generator
 * @param width Width in pixels
 * @param height Height in pixels
 * @param value Receives the value of the pattern of each pixel row by row, 0..1
 * @param id Receives the random block or cell id of each pixel, 0..1, 0 for GenNoise
 * @param tone Receives the tone of the block or cell of each pixel, 0..tones - 1, 0 without
 * tones and for GenNoise; may be NULL
 */
void box_texture_gen_pattern(
    const TextureGenLayer *layer,
    int32_t seed,
    int32_t width,
    int32_t height,
    float *value,
    float *id,
    int32_t *tone);

/** Drop the load in flight of a texture: the completion of its decode is skipped and a
 * generation for it made before keeps its image.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param e The texture entity
 */
void box_texture_cancel(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t e);

/** Get the registry entry of a texture entity.
 *
 * @param t The registry, may be NULL
 * @param e The texture entity
 * @return The entry, NULL when the entity has no TextureEntry
 */
box_texture_t* box_texture_entry(
    const box_textures_t *t,
    ecs_entity_t e);

/** Write the status of a texture.
 *
 * @param world The world or a stage
 * @param e The texture entity
 * @param state Progress of the load
 * @param revision Loads that succeeded
 * @param error Why the load failed, NULL unless it failed
 */
void box_texture_status(
    ecs_world_t *world,
    ecs_entity_t e,
    LoadState state,
    int32_t revision,
    const char *error);

/** Get the loads of a texture that succeeded.
 *
 * @param world The world or a stage
 * @param e The texture entity
 * @return The revision of its status, 0 without one
 */
int32_t box_texture_revision(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Fail the load of a texture without a job, dropping the result of the load in flight.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param e The texture entity
 * @param error Why it failed
 */
void box_texture_fail(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t e,
    const char *error);

/** Load the image of a texture entity from its TexturePixels, TexturePath, TextureGen or
 * TextureGraph; two of the last three on one entity is an error. A TextureGen is generated by
 * the next texture update, with the textures derived from it.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param e The texture entity
 */
void box_texture_load(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t e);

/** Scale a size down so its largest dimension is at most the texture quality, keeping its
 * aspect ratio, and round it.
 *
 * @param width Width
 * @param height Height
 * @param quality Largest dimension, 0 for none
 * @param width_out Receives the width, at least 1
 * @param height_out Receives the height, at least 1
 */
void box_texture_cap(
    double width,
    double height,
    int32_t quality,
    int32_t *width_out,
    int32_t *height_out);

/** Compute the size of an image capped by the texture quality, keeping its aspect ratio.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param width Requested width, 0 for 512
 * @param height Requested height, 0 for the width
 * @param width_out Receives the width, at least 1
 * @param height_out Receives the height, at least 1
 */
void box_texture_capped_size(
    const ecs_world_t *world,
    box_textures_t *t,
    int32_t width,
    int32_t height,
    int32_t *width_out,
    int32_t *height_out);

/** Create the node kind registry, register the built in kinds and the build of the graphs.
 *
 * @param world The world
 * @param t The registry
 */
void box_texture_graphs_init(
    ecs_world_t *world,
    box_textures_t *t);

/** Write the window elements of a lattice: per octave the cell of the window origin as two
 * i32 and its fraction as two f32, (x, z) at the octave frequency, multiplied in double
 * precision for the shader to step in single precision. A frequency of 0 or less writes zeros.
 *
 * @param origin World x and z of the origin of the window
 * @param frequency Frequency of the first octave
 * @param lacunarity Factor from the frequency of one octave to the next
 * @param octaves Octaves to write
 * @param out Receives one vec4 per octave
 */
void box_texture_window_lattice(
    const double origin[2],
    float frequency,
    float lacunarity,
    int32_t octaves,
    uint32_t *out);

/** Register a node kind with a function that evaluates its nodes on the CPU. Without a WGSL
 * function in desc the kind is evaluated on the CPU only: it is not reflected in a
 * TextureNodeKind nor sent to the backend, and a TextureGraph with one of its nodes fails.
 *
 * @param world The world
 * @param desc The kind
 * @param cpu Its CPU function
 * @return The id of the kind, 0 when the description is invalid
 */
int32_t box_texture_node_register_cpu(
    ecs_world_t *world,
    const box_texture_node_desc_t *desc,
    box_texture_node_cpu_t cpu);

/** Give the built in node kinds the CPU evaluates their CPU function: TexConstant, TexSplit,
 * TexAdd, TexMultiply, TexDivide, TexMax, TexFloor, TexRamp and TexNormal.
 *
 * @param t The registry, with the built in kinds registered
 */
void box_texture_cpu_register(
    box_textures_t *t);

/** Get a value an input of a node evaluated on the CPU reads at a texel: a channel of its input
 * node, a Scalar node broadcast to every channel, or of the constant of the input.
 *
 * @param node The node
 * @param input Index of the input
 * @param texel Index of the texel, row by row
 * @param channel Channel, 0 to 3
 * @return The value
 */
double box_texture_cpu_input(
    const box_texture_cpu_node_t *node,
    int32_t input,
    int32_t texel,
    int32_t channel);

/** Store a value in 0..1 as a byte, as the images of the CPU evaluation store it.
 *
 * @param v The value
 * @return floor(255 v + 0.5), clamped to 0..255
 */
uint8_t box_texture_cpu_byte(
    double v);

/** Decode a display encoded value in 0..1 to linear light, as box_texgraph_linear.
 *
 * @param v The value, clamped to 0..1
 * @return The linear value
 */
double box_texture_cpu_linear(
    double v);

/** Encode a linear value in 0..1 for display, as box_texgraph_srgb.
 *
 * @param v The value, clamped to 0..1
 * @return The display encoded value
 */
double box_texture_cpu_srgb(
    double v);

/** What the CPU functions of the nodes of a graph are, taken on the main thread for an
 * evaluation on a worker */
typedef struct box_texture_cpu_step_t {
    box_texture_node_cpu_t cpu; /**< CPU function of the kind of the node */
    int32_t param_size;         /**< param_size of the kind of the node */
} box_texture_cpu_step_t;

/** An image a CPU evaluation of a graph stores */
typedef struct box_texture_cpu_output_t {
    int32_t node;               /**< Index of the node whose value it stores */
    TextureGraphFormat format;  /**< GraphColor or GraphLinear of a Vector, or GraphSingle */
    uint8_t *pixels;            /**< Receives the RGBA8 rows, R8 for GraphSingle, owned */
} box_texture_cpu_output_t;

/** A compiled graph being built from node values instead of node entities */
typedef struct box_texture_graph_build_t box_texture_graph_build_t;

/** Start building a compiled graph on DomainPlane from node values, as a TextureGen lowers.
 *
 * @param world The world
 * @param t The registry
 * @return The build, ended with box_texture_graph_make_end
 */
box_texture_graph_build_t* box_texture_graph_make(
    ecs_world_t *world,
    box_textures_t *t);

/** Append a node to a graph being built, after its input nodes.
 *
 * @param b The build
 * @param component The node component, of a registered kind
 * @param value The node value, whose entity members are ignored
 * @param inputs Index of the node of each input, -1 for its constant; NULL for none
 * @return Index of the node
 */
int32_t box_texture_graph_make_node(
    box_texture_graph_build_t *b,
    ecs_entity_t component,
    const void *value,
    const int32_t *inputs);

/** Compile a graph being built, with the size, capped, and the format of a TextureGraph; its
 * output is the last node. Frees the build.
 *
 * @param b The build
 * @param graph The size and the format
 * @param error Receives why a node is invalid, freed with ecs_os_free, NULL on success
 * @return The compiled graph, owned by the caller, NULL on failure
 */
box_texture_graph_t* box_texture_graph_make_end(
    box_texture_graph_build_t *b,
    const TextureGraph *graph,
    char **error);

/** Evaluate one node on the CPU over images of its inputs, such as a TexNormal of a height.
 *
 * @param world The world
 * @param t The registry
 * @param component The node component, of a kind with a CPU function
 * @param value The node value, whose entity members are ignored
 * @param inputs Value of each input, NULL for the constant of the input; NULL for none
 * @param channels Values per texel of each input, 1 or 4
 * @param width Width of the images
 * @param height Height of the images
 * @param out Receives the value, four values per texel for a Vector node
 * @return Why it cannot be evaluated, freed with ecs_os_free, NULL on success
 */
char* box_texture_cpu_node_eval(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t component,
    const void *value,
    const double *const *inputs,
    const int32_t *channels,
    int32_t width,
    int32_t height,
    double *out);

/** Take the CPU functions of the nodes of a compiled graph on the main thread.
 *
 * @param t The registry
 * @param graph The graph
 * @param steps Receives a step per node, freed with ecs_os_free, NULL on failure
 * @return Why the graph cannot be evaluated on the CPU, freed with ecs_os_free, NULL on success
 */
char* box_texture_graph_cpu_steps(
    const box_textures_t *t,
    const box_texture_graph_t *graph,
    box_texture_cpu_step_t **steps);

/** Evaluate a compiled graph on DomainPlane on the CPU, on any thread, in double precision:
 * every node over the whole image once, in order, each value freed after its last reader, and
 * store the values of the outputs. The same graph gives the same bytes on every platform.
 *
 * @param graph The graph
 * @param steps The CPU function of each node, see box_texture_graph_cpu_steps
 * @param outputs The images to store, receive their pixels
 * @param output_count Number of outputs
 * @return Why it failed, freed with ecs_os_free, NULL on success
 */
char* box_texture_graph_cpu_eval(
    const box_texture_graph_t *graph,
    const box_texture_cpu_step_t *steps,
    box_texture_cpu_output_t *outputs,
    int32_t output_count);

/** Register the math node kinds, one per operation: TexAdd, TexMultiply, TexRemap, ...
 *
 * @param world The world
 */
void box_texture_math_register(
    ecs_world_t *world);

/** Register the TexNoise node kind.
 *
 * @param world The world
 */
void box_texture_noise_register(
    ecs_world_t *world);

/** Register the TexFlow and TexTransmittance node kinds.
 *
 * @param world The world
 */
void box_texture_flow_register(
    ecs_world_t *world);

/** Register the TexErosion node kind.
 *
 * @param world The world
 */
void box_texture_erosion_register(
    ecs_world_t *world);

/** Pack the outline of a TexAreaDistance: the reference point a texel counts the crossings of
 * the polygon to and whether it is inside, the center of an ellipse or rectangle, then (start,
 * end) of each segment, relative to an origin (graph_ground.c).
 *
 * @param node The TexAreaDistance
 * @param origin The origin the elements are relative to, NULL for none
 * @param area The area the elements are for, only the segments within range of it, NULL for all
 * @param max Most elements
 * @param out Receives a vec4 per element
 * @param count Receives the number of elements written
 * @return Why the shape is invalid, freed with ecs_os_free, NULL when it is valid
 */
char* box_texture_area_pack(
    const void *node,
    const double *origin,
    const double *area,
    int32_t max,
    uint32_t *out,
    int32_t *count);

/** Test a segment against a rectangle expanded by the sampling radius.
 *
 * @param rect Horizontal rectangle
 * @param segment Endpoints of the segment
 * @param reach Maximum distance to consider
 * @return Whether the segment is near
 */
bool box_texture_segment_near(
    const double rect[4],
    const double segment[4],
    double reach);

/** Register the TexFootprint and TexWindShadow node kinds.
 *
 * @param world The world
 */
void box_texture_ground_register(
    ecs_world_t *world);

/** Register the TexRubble, TexHash and TexCurvature node kinds with their CPU functions.
 *
 * @param world The world
 */
void box_texture_stone_register(
    ecs_world_t *world);

/** Register the built in node kinds.
 *
 * @param world The world
 */
void box_texture_nodes_register(
    ecs_world_t *world);

/** Get the type that follows the inputs a node reads: a Vector when one of them has a Vector
 * node, else a Scalar when one has a Scalar node, else a Vector.
 *
 * @param inputs Type of the node of each input, TexAny for none
 * @param used Bit j set when input j is read
 * @return The type
 */
TextureValueType box_texture_graph_follow(
    const TextureValueType *inputs,
    uint32_t used);

/** Free the node kinds and the graph lists of a registry.
 *
 * @param t The registry
 */
void box_texture_graphs_fini(
    box_textures_t *t);

/** Free the compiled graph and the reached entities of a registry entry.
 *
 * @param t The registry
 * @param tex The entry
 */
void box_texture_graph_clear(
    box_textures_t *t,
    box_texture_t *tex);

/** Free a compiled graph.
 *
 * @param graph The graph, may be NULL
 */
void box_texture_graph_free(
    box_texture_graph_t *graph);

/** Put a texture in the list of graphs the next graph build looks at.
 *
 * @param t The registry
 * @param tex The entry of the texture
 */
void box_texture_graph_list(
    box_textures_t *t,
    box_texture_t *tex);

/** Mark every graph dirty that reached an entity in its last build, such as a node or a
 * texture it samples, or every graph.
 *
 * @param t The registry
 * @param e The entity, 0 for every graph
 */
void box_texture_graphs_touch(
    box_textures_t *t,
    ecs_entity_t e);

/** Build the TextureGraph of a texture at the next graph build, showing it as loading.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param e The texture entity
 */
void box_texture_graph_request(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t e);

/** Get a node kind by id.
 *
 * @param t The registry
 * @param id The id, from 1
 * @return The kind, NULL when no kind has the id
 */
box_texture_node_kind_t* box_texture_node_kind(
    const box_textures_t *t,
    int32_t id);

/** Get the WGSL source of a node kind, reading its file the first time and watching it.
 *
 * @param world The world
 * @param t The registry
 * @param kind The kind
 * @return The source, empty when the file cannot be read
 */
const char* box_texture_node_kind_source(
    ecs_world_t *world,
    const box_textures_t *t,
    box_texture_node_kind_t *kind);

/** Read the file of a node kind again at its next send, after it changed, and build the graphs
 * again.
 *
 * @param world The world
 * @param t The registry
 * @param component The component of the kind
 */
void box_texture_node_kind_reload(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t component);

/** Get the registry of a world.
 *
 * @param world The world
 * @return The registry, NULL when box.texture is not imported
 */
box_textures_t* box_textures_get(
    const ecs_world_t *world);

/** Get the backend handle of a texture entity whose image the backend has.
 *
 * @param t The registry, may be NULL
 * @param e The texture entity
 * @return The handle, 0 when the backend has no image of the entity
 */
uint32_t box_textures_handle(
    const box_textures_t *t,
    ecs_entity_t e);

/** Get the revision of the image of a texture entity, which changes with every image sent to
 * the backend.
 *
 * @param t The registry, may be NULL
 * @param e The texture entity
 * @return The images of the entity sent, 0 before the first
 */
uint32_t box_textures_revision(
    const box_textures_t *t,
    ecs_entity_t e);

/** Get the CPU copy of a texture entity.
 *
 * @param t The registry, may be NULL
 * @param e The texture entity
 * @return The copy, NULL when the entity has no TextureReadback state
 */
box_texture_readback_t* box_texture_readback_get(
    const box_textures_t *t,
    ecs_entity_t e);

/** Put the CPU copy of a texture in the list of copies to update, when it has one.
 *
 * @param t The registry
 * @param e The texture entity
 */
void box_texture_readback_touch(
    box_textures_t *t,
    ecs_entity_t e);

/** Free the texels of a CPU copy, which is then not ready.
 *
 * @param t The registry of the copy
 * @param rb The copy
 */
void box_texture_readback_clear(
    box_textures_t *t,
    box_texture_readback_t *rb);

/** Replace the texels of a CPU copy, scaled down to a mip level.
 *
 * @param t The registry of the copy
 * @param rb The copy
 * @param data The texels in format, taken
 * @param width Their width
 * @param height Their height
 * @param format Their layout
 * @param revision Image revision they are of
 * @param level Mip level of the copy, each level halves the size
 */
void box_texture_readback_store(
    box_textures_t *t,
    box_texture_readback_t *rb,
    void *data,
    int32_t width,
    int32_t height,
    TextureReadbackFormat format,
    uint32_t revision,
    int32_t level);

/** Register the TextureReadback observers and the script functions of the copies.
 *
 * @param world The world, in the scope of box.texture
 * @param t The registry
 */
void box_texture_readbacks_init(
    ecs_world_t *world,
    box_textures_t *t);

/** Load textures again, for a new texture quality.
 *
 * @param world The world
 * @param t The registry
 */
void box_textures_reload(
    ecs_world_t *world,
    box_textures_t *t);

/** Get the anisotropic samples of the samplers, the most any surface asks for from 1 to 16,
 * computing it on first use. The texture update computes it again when a surface changed.
 *
 * @param world The world or a stage
 * @param t The registry
 * @return The samples
 */
uint32_t box_textures_anisotropy(
    const ecs_world_t *world,
    box_textures_t *t);

/** The file that keeps the image of the graph of a texture (TextureGraphFiles) */
typedef struct box_texture_cache_entry_t {
    char *path;                 /**< The image file */
    uint64_t key;               /**< Hash of what the graph computes its image from */
    uint32_t ticket;            /**< Ticket of the readback of the image to write, 0 for none */
    bool write;                 /**< The file did not have the image: it is written once the
                                 *   backend evaluated the graph */
} box_texture_cache_entry_t;

/** Give a texture a new image: queue it for the backend, set its Texture size and make its
 * status Ready at the next revision.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param tex The registry entry of the texture
 * @param pixels The rows of the image, taken over
 * @param width Width of the image
 * @param height Height of the image
 * @param single_channel Whether the rows are R8 instead of RGBA8
 */
void box_texture_accept(
    ecs_world_t *world,
    box_textures_t *t,
    box_texture_t *tex,
    uint8_t *pixels,
    int32_t width,
    int32_t height,
    bool single_channel);

/** Get the bytes of a texel of the image of a TextureGraph.
 *
 * @param format The format of the image
 * @return 1 for GraphSingle, 8 for GraphHdr, 16 for GraphFloat4, else 4
 */
int32_t box_texture_graph_texel_size(
    TextureGraphFormat format);

/** Get the layout of the CPU copy of the image of a TextureGraph.
 *
 * @param format The format of the image
 * @return The layout of its texels
 */
TextureReadbackFormat box_texture_graph_readback_format(
    TextureGraphFormat format);

/** Queue the compiled graph of a texture for the backend.
 *
 * @param t The registry
 * @param tex The texture, with a graph
 */
void box_texture_graph_queue(
    box_textures_t *t,
    box_texture_t *tex);

/** Send the graph of a texture whose image was read from its file to the backend, which then
 * evaluates it: to read one of its nodes, or after its pixels are gone. The image stays until
 * the evaluation replaces it.
 *
 * @param t The registry
 * @param tex The texture
 */
void box_texture_graph_evaluate(
    box_textures_t *t,
    box_texture_t *tex);

/** Start reading the image of the graph a texture just took from its file, when the image of the
 * graph is kept in a file: the read gives the texture its image, or sends the graph to the
 * backend when the file does not have it.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param tex The texture, with its new graph
 * @return Whether the read started; the graph is not queued for the backend then
 */
bool box_texture_cache_load(
    ecs_world_t *world,
    box_textures_t *t,
    box_texture_t *tex);

/** Find the files that keep the images of a generation, when the images of the script file
 * that declares its field are kept: the job gets a file per image, named by the hash of the graph
 * and the node and format of the image.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param field The entity with the layers of the generation
 * @param job The job of the generation, with its graph and outputs
 */
void box_texture_cache_gen_files(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t field,
    box_texture_job_t *job);

/** Read the images of a generation from their files on a worker, all or none.
 *
 * @param job The job of the generation, with its files
 * @return Whether every image was read; the outputs of the job hold their pixels then
 */
bool box_texture_cache_gen_read(
    box_texture_job_t *job);

/** Write the images of a generation that were evaluated to their files, on a worker.
 *
 * @param world The world
 * @param t The registry
 * @param job The job of the generation, with its files and the pixels of its outputs
 */
void box_texture_cache_gen_store(
    ecs_world_t *world,
    box_textures_t *t,
    const box_texture_job_t *job);

/** Write an image of a graph the backend read back for its file to the file, on a worker.
 *
 * @param world The world
 * @param t The registry
 * @param texture The texture entity
 * @param ticket Ticket of the readback
 * @param texels The texels of the image, taken when they are written
 * @param width Width of the image
 * @param height Height of the image
 * @param format Layout of the texels
 */
void box_texture_cache_store(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t texture,
    uint32_t ticket,
    void **texels,
    int32_t width,
    int32_t height,
    TextureReadbackFormat format);

/** Free the file entry of a texture.
 *
 * @param entry The entry, may be NULL
 */
void box_texture_cache_free(
    box_texture_cache_entry_t *entry);

/** Create the state of the image files of a registry.
 *
 * @param t The registry
 */
void box_texture_caches_init(
    box_textures_t *t);

/** Free the state of the image files of a registry.
 *
 * @param t The registry
 */
void box_texture_caches_fini(
    box_textures_t *t);

/** Remove the image files that no graph asked for from the folders of the scripts whose code
 * changed, once no graph asked for another file since the last call and no generation is
 * waiting. Called every frame.
 *
 * @param t The registry
 */
void box_texture_caches_update(
    box_textures_t *t);

/** Decode an image file in memory: a PNG into bytes, or a Radiance .hdr into floats.
 *
 * @param data The bytes of the file
 * @param size Bytes of the file
 * @param channels Channels per texel of the result, added or dropped as stb_image does
 * @param hdr Whether the file is a Radiance .hdr, decoded into floats
 * @param width Receives the width
 * @param height Receives the height
 * @return The texels row by row from the top, freed with ecs_os_free, NULL when the file is not
 * of the kind or cannot be decoded
 */
void* box_texture_decode_memory(
    const void *data,
    int32_t size,
    int32_t channels,
    bool hdr,
    int32_t *width,
    int32_t *height);

/** Decompress a zlib stream into a buffer of the size it decompresses to.
 *
 * @param data The stream
 * @param size Bytes of the stream
 * @param out Receives the bytes
 * @param out_size Bytes the stream decompresses to
 * @return Whether the stream decompressed to exactly out_size bytes
 */
bool box_texture_inflate(
    const void *data,
    int32_t size,
    void *out,
    int32_t out_size);

#endif
