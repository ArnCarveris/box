/**
 * @file box/texture.h
 * @brief Texture components: images loaded from files on the job system.
 *
 * A TexturePath loads a raster image (stb_image) or an SVG (resvg) on a worker thread; the
 * engine then writes Texture and TextureStatus, and PbrTextures (box/material.h) samples it.
 *
 * A TextureGen generates a seamless height, albedo or normal map from noise, blocks and cells
 * instead, on the job system as well. A TextureGraph computes its image from a graph of node
 * entities on the render backend.
 */

#ifndef BOX_TEXTURE_H
#define BOX_TEXTURE_H

#include "types.h"
#include "curve.h"

#ifdef BOX_TEXTURE_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Size of a loaded texture, written by the engine when a load succeeds */
ECS_STRUCT(Texture, {
    int32_t width;  /**< Width in pixels */
    int32_t height; /**< Height in pixels */
});

/** Texture loaded from an image file, which writes Texture and TextureStatus.
 *
 * Raster formats load with stb_image, .svg files render with resvg at the requested size (one
 * dimension keeps the aspect ratio). Set linear for images made to be sampled without sRGB
 * decoding, single_channel for a mask such as a light cookie: R8Unorm, a quarter of RGBA8.
 *
 * The largest dimension is capped by Surface.texture_quality. Changing a member loads the
 * image again, and so does a change of its file that FileWatch (box/app.h) sees; the previous
 * image stays in use until the new one is ready.
 */
ECS_STRUCT(TexturePath, {
    char *path;     /**< Image file, relative to the working directory or an ancestor of it */
    int32_t width;  /**< Requested width in pixels, 0 for source width. */
    int32_t height; /**< Requested height in pixels, 0 for source height. */
    bool linear;    /**< The color channels hold linear light, not sRGB, default off: they are
                     *   encoded to sRGB on load, so the layers that decode color read them as
                     *   they are stored. Alpha is kept; leave it off for ORM and normal maps */
    bool single_channel; /**< Load as R8Unorm with mips, default off: the red channel as stored,
                          *   linear has no effect. Layers, UI images, particle sprites and other
                          *   bindings of its Texture sample it as (r, 0, 0, 1), as WebGPU does */
});

/** Pattern of a layer of a TextureGen */
ECS_ENUM(TextureGenPattern, {
    GenNoise = 0,  /**< Periodic fbm gradient (Perlin) noise, 0..1 around 0.5 */
    GenBlocks = 1, /**< Courses of blocks or planks: 1 on a face, 0 in the gaps, beveled; each
                    *   block has a random id and a tone in the order of tone_order */
    GenCells = 2   /**< Periodic Voronoi cells, by the distance to the nearest point or edge */
});

/** How a layer of a TextureGen combines with the sum of the layers before it */
ECS_ENUM(TextureGenOp, {
    GenAdd = 0,      /**< Add the layer, the default */
    GenMultiply = 1, /**< Multiply the sum by the layer */
    GenMax = 2       /**< Keep the larger of the sum and the layer */
});

/** What the value of a GenCells layer measures */
ECS_ENUM(TextureGenDistance, {
    GenNearest = 0, /**< Distance to the nearest point in cell sizes: 0 at the point, the default */
    GenEdge = 1     /**< Difference of the distances to the two nearest points in cell sizes,
                     *   0 on the border between two cells, through a smoothstep over edge */
});

/** Order of the tones of the blocks of a GenBlocks layer, see TextureGenLayer.tones */
ECS_ENUM(TextureGenToneOrder, {
    GenToneRandom = 0,  /**< A random tone per block, independent of its random id, the
                         *   default */
    GenToneChecker = 1, /**< Tone (course + block) % tones: a checker for two tones */
    GenToneCourses = 2, /**< Tone course % tones: alternating courses */
    GenToneColumns = 3  /**< Tone block % tones: alternating blocks along each course, the same in
                         *   every course */
});

/** What a TextureGen stores */
ECS_ENUM(TextureGenOutput, {
    GenHeight = 0, /**< The height field as a single channel texture (R8Unorm), the default */
    GenAlbedo = 1, /**< The height field mapped through the color ramp, RGBA8, opaque; with a
                    *   palette the ramp color times the palette color of the tone */
    GenNormal = 2  /**< Tangent space normal map of the height field, green up the image, stored */
});

/** Layer of the height field of a TextureGen: a pattern with its weight in the sum.
 *
 * Positions are fractions of the texture, so a layer looks the same at every size, and members of
 * the other patterns are ignored. Its randomness comes from TextureGen.seed and seed.
 *
 * Two block or cell layers with the same seed and counts share their cuts or points, such as a
 * mortar mask and a dome of the same cells; noise layers of another frequency are independent.
 */
ECS_STRUCT(TextureGenLayer, {
    TextureGenPattern kind; /**< Pattern, default GenNoise */
    TextureGenOp op;        /**< How the layer combines with the layers before it, default GenAdd */
    float amount;           /**< Weight of the pattern; a layer with neither amount, id_amount
                             *   nor tone_amount weighs 1. May be negative */
    float id_amount;        /**< Weight of the random per block or per cell id in 0..1, which
                             *   varies the stones on top of their tone; GenNoise has no id */
    int32_t seed;           /**< Mixed with TextureGen.seed for the randomness of the layer */
    int32_t tones;          /**< GenBlocks and GenCells: number of tones a block or cell takes,
                             *   which pick the TextureGen.palette color; 0 for none. Without a
                             *   seam when courses or per_course is a multiple of tones */
    TextureGenToneOrder tone_order; /**< GenBlocks: order of the tones, default GenToneRandom;
                                     *   GenCells take every order as GenToneRandom */
    float tone_amount;      /**< Weight of the tone level tone / (tones - 1) in the height, 0
                             *   for one tone; the default 0 keeps the tone out of the height,
                             *   so a palette colors blocks without changing the normal map */
    float frequency;        /**< GenNoise: lattice cells across the width in the first octave,
                             *   rounded to a whole number so it tiles, default 4; down the
                             *   height as many per pixel */
    int32_t octaves;        /**< GenNoise: octaves of the fbm, default 1 */
    float lacunarity;       /**< GenNoise: frequency factor from one octave to the next, default
                             *   2; the frequency of each octave is rounded to a whole number */
    float gain;             /**< GenNoise: amplitude factor from one octave to the next, default
                             *   0.5 */
    int32_t courses;        /**< GenBlocks: courses down the texture, default 8 */
    int32_t per_course;     /**< GenBlocks: blocks along a course, default 4 */
    float gap;              /**< GenBlocks: width of the joints as a fraction of the width */
    float jitter;           /**< GenBlocks: random shift of each cut, up to +-jitter blocks */
    float stagger;          /**< GenBlocks: shift of every second course in blocks */
    float softness;         /**< GenBlocks: width of the bevel from a joint to the face as a
                             *   fraction of the width, default 1.3 times gap; with neither a
                             *   hard edge */
    int32_t count;          /**< GenCells: approximate number of cells, default 64 */
    float squash;           /**< GenCells: distances down the texture count squash times, so the
                             *   cells are squash times wider than high, default 1 */
    float edge;             /**< GenCells: width of the smoothstep of GenEdge in cell sizes,
                             *   default 0.25 */
    TextureGenDistance distance; /**< GenCells: what the value measures, default GenNearest */
});

/** Key of the color ramp of a TextureGen. In script {position, {r, g, b}}. */
ECS_STRUCT(TextureGenKey, {
    float position; /**< Height of the key in 0..1, after the position of the previous key */
    rgb color;      /**< Display encoded color at the height */
});

/** Texture generated from a description on the job system, written to Texture and TextureStatus
 * as a TexturePath is, so every user of a texture samples it unchanged.
 *
 * The layers make a height field: each pattern weighted by amount and id_amount, combined in order
 * by its op from 0, scaled to span 0..1. With a source, the output derives from the field of the
 * source at its size: GenAlbedo through colors, GenNormal by central differences across the wrap.
 *
 * It tiles, gives the same bytes on every platform and is capped by Surface.texture_quality. A
 * change regenerates it, keeping the previous image meanwhile. A source without a TextureGen by
 * the next frame fails it. A TextureGen and a TexturePath on one entity is an error.
 *
 * @par Ashlar of generate.py: the blocks are the face mask, their id the tone of each stone (ids *
 * 0.2), the two noise layers its fine and big noise.
 * @code
 * ashlar_height {
 *   Gen: {
 *     width: 512, height: 512, seed: 11
 *     layers: [
 *       {kind: GenBlocks, courses: 8, per_course: 4, gap: 0.006, jitter: 0.22, stagger: 0.5,
 *        amount: 0.8, id_amount: 0.2}
 *       {kind: GenNoise, frequency: 16, octaves: 4, amount: 0.2}
 *       {kind: GenNoise, frequency: 4, octaves: 3, amount: 0.18, seed: 1}
 *     ]
 *   }
 * }
 * ashlar {
 *   Gen: {source: ashlar_height, output: GenAlbedo,
 *                colors: [{0, {150, 146, 138}}, {0.5, {214, 208, 196}}, {1, {240, 234, 222}}]}
 * }
 * ashlar_n { Gen: {source: ashlar_height, output: GenNormal, strength: 3} }
 * @endcode
 * @par Cobble of generate.py: 100 cells, a mortar mask of the narrow smoothstep of the edge
 * distance with the cell id as tone (smooth(2, 7, edge) of about 51 pixel cells), a dome of the
 * wide one (sqrt(edge / 22)) and fine noise; the ramp puts the dark joints at the bottom.
 * @code
 * cobble_height {
 *   Gen: {
 *     width: 512, height: 512, seed: 111
 *     layers: [
 *       {kind: GenCells, count: 100, distance: GenEdge, edge: 0.14, amount: 0.5,
 *        id_amount: 0.15}
 *       {kind: GenCells, count: 100, distance: GenEdge, edge: 0.45, amount: 0.6}
 *       {kind: GenNoise, frequency: 32, octaves: 3, amount: 0.15}
 *     ]
 *   }
 * }
 * cobble {
 *   Gen: {source: cobble_height, output: GenAlbedo,
 *                colors: [{0, {72, 66, 58}}, {0.3, {120, 114, 106}}, {1, {222, 214, 202}}]}
 * }
 * cobble_n { Gen: {source: cobble_height, output: GenNormal, strength: 3.6} }
 * @endcode
 * @par Two-tone checker floor: the tone of each tile picks its palette color, a ramp near white
 * darkens the joints, and the random id and the noise vary the tiles of one tone.
 * @code
 * floor_height {
 *   Gen: {
 *     width: 512, height: 512, seed: 5
 *     layers: [
 *       {kind: GenBlocks, courses: 2, per_course: 2, gap: 0.004, softness: 0.006,
 *        tones: 2, tone_order: GenToneChecker, amount: 0.9, id_amount: 0.05}
 *       {kind: GenNoise, frequency: 16, octaves: 3, amount: 0.05}
 *     ]
 *   }
 * }
 * floor {
 *   Gen: {source: floor_height, output: GenAlbedo,
 *                palette: [{92, 103, 101}, {39, 53, 55}],
 *                colors: [{0, {120, 120, 120}}, {0.6, {235, 235, 235}}, {1, {255, 255, 255}}]}
 * }
 * floor_n { Gen: {source: floor_height, output: GenNormal, strength: 2} }
 * @endcode
 */
ECS_STRUCT(TextureGen, {
    int32_t width;                  /**< Width in pixels, 0 for 512; ignored with a source */
    int32_t height;                 /**< Height in pixels, 0 for the width; ignored with a source */
    int32_t seed;                   /**< Seed of the randomness of every layer */
    ecs_vec(TextureGenLayer) layers; /**< Layers of the height field, in order */
    ecs_entity_t source;            /**< Generator whose height field this one derives from, 0
                                     *   to use its own layers */
    TextureGenOutput output;        /**< What is stored, default GenHeight */
    ecs_vec(TextureGenKey) colors;  /**< Color ramp of GenAlbedo by height; gray without keys,
                                     *   white with a palette */
    ecs_vec(rgb) palette;           /**< GenAlbedo: display encoded color per tone of the layer
                                     *   palette_layer, palette[tone % count], multiplied by the
                                     *   ramp color; a layer without tones takes one per color */
    int32_t palette_layer;          /**< Layer of the height field (of the source with one)
                                     *   whose tone picks the palette color, default 0; it must
                                     *   exist and not be GenNoise */
    float strength;                 /**< Steepness of GenNormal, 1 when added, 0 for flat:
                                     *   strength times the change of height per pixel of a 512
                                     *   pixel wide texture, whatever its size */
});

/** Coordinates a TextureGraph is evaluated over, which TexCoords outputs.
 *
 * On DomainWorld the patterns (TexNoise, TexCells) add the window origin in double precision, so
 * their value is of the absolute position and does not repeat, as precise at a million meters as at
 * the origin.
 */
ECS_ENUM(TextureGraphDomain, {
    DomainPlane = 0,  /**< The image plane: (u, v, 0, 1) with u and v in 0..1, v 0 at the top,
                       *   the default */
    DomainSphere = 1, /**< The unit sphere of an equirectangular image: (x, y, z, 1), the
                       *   direction of the texel, y up */
    DomainWorld = 2   /**< A rectangle of the ground of the world (TextureGraph.window): (x, z, 0,
                       *   1) in meters from its origin, texels at the corners of a grid from (0, 0)
                       *   to window.width, so adjacent windows share edge texels */
});

/** What the image of a TextureGraph stores */
ECS_ENUM(TextureGraphFormat, {
    GraphColor = 0,  /**< RGBA8 display encoded from the linear output, the default; the
                      *   format of colors such as a TexRamp outputs */
    GraphLinear = 1, /**< RGBA8 stored as the output is, for normal and ORM maps */
    GraphSingle = 2, /**< R8 of the first channel of the output, as a GenHeight TextureGen */
    GraphHdr = 3,    /**< RGBA16Float of the linear output, for emissive maps */
    GraphFloat = 4,  /**< R32Float of the first output channel as computed, such as heights in
                      *   meters; one level, no interpolate. Unfilterable on the web: read it with
                      *   textureLoad; material layers and cookies use their default */
    GraphFloat4 = 5  /**< RGBA32Float of the output as computed, as GraphFloat with four
                      *   channels */
});

/** Rectangle of the ground of the world a TextureGraph on DomainWorld covers.
 *
 * The texel (i, j) of a w x h image is at (x + i * width / (w - 1), z + j * depth / (h - 1)), so a
 * window at the x of another plus its width continues it, sharing edge texels. TextureGraph
 * entities can output one node with different windows, as terrain tiles, cached per window.
 */
ECS_STRUCT(TextureGraphWindow, {
    double x;    /**< World x of the first column in meters */
    double z;    /**< World z of the first row in meters */
    float width; /**< Meters from the first to the last column, 0 for one meter per texel */
    float depth; /**< Meters from the first to the last row, 0 for the texel spacing of width */
});

/** Type of a value that flows between the nodes of a TextureGraph */
ECS_ENUM(TextureValueType, {
    TexScalar = 0, /**< One float */
    TexVector = 1, /**< Four floats */
    TexAny = 2     /**< Either: an input that takes both, a Scalar broadcast to the four
                    *   channels, or the output of a kind whose type follows its inputs */
});

/** Texture whose image a graph of node entities computes per texel on the render backend.
 *
 * Each node entity has one node component such as TexMultiply, whose entity members are its
 * inputs; the graph is the output node and every node it reaches. A change of either builds it
 * again. It writes Texture and TextureStatus as a TexturePath does, capped by texture_quality.
 *
 * A cycle, a deleted node, an entity without a node component by the next frame or an input of
 * the wrong type fails it, and so does a TexturePath or a TextureGen on the same entity.
 *
 * @code
 * plating {
 *   uv     { nodes.Coords: {} }
 *   bright { nodes.Multiply: {a: uv, b_value: {0.5, 0.5, 0.5, 1}} }
 *   tinted { nodes.Add: {a: bright, b_value: {0.2, 0.1, 0.05, 0}} }
 *   Graph: {output: tinted, width: 1024}
 * }
 * @endcode
 */
ECS_STRUCT(TextureGraph, {
    ecs_entity_t output;       /**< Node whose value becomes the image */
    int32_t width;             /**< Width in pixels, 0 for 512 */
    int32_t height;            /**< Height in pixels, 0 for the width */
    TextureGraphDomain domain; /**< Coordinates of the texels, default DomainPlane */
    float longitude_start;     /**< Left edge longitude in radians on DomainSphere, as
                                *   EllipsoidShell.longitude_start, showing what an EllipsoidShell
                                *   of the same ranges shows; ignored on DomainPlane */
    float longitude_end;       /**< Longitude of the right edge, equal to the start for the
                                *   whole longitude, at most a turn from the start */
    float latitude_start;      /**< Latitude of the top edge in radians, -pi / 2 to pi / 2, as
                                *   EllipsoidShell.latitude_start */
    float latitude_end;        /**< Latitude of the bottom edge, equal to the start for the
                                *   whole latitude */
    TextureGraphWindow window; /**< Rectangle of the world on DomainWorld, ignored on the
                                *   other domains */
    TextureGraphFormat format; /**< What the image stores, default GraphColor */
    float rate;                /**< Updates per second of an animated graph, 0 for every frame.
                                *   An animated graph whose image no draw sampled in the
                                *   previous frame skips its updates until one samples it */
    bool interpolate;          /**< With a rate, the image of an animated graph crossfades its
                                *   keys k and k + 1 of the clock (time k / rate), evaluated one
                                *   ahead, by fract(time * rate), in linear light for GraphColor.
                                *
                                *   Keeps two key images (TextureGraphStats.key_bytes); ignored by
                                *   GraphSingle, GraphFloat, GraphFloat4 and static graphs. A paused
                                *   clock shows a fixed image; a jump or an edit evaluates both.
                                *
                                *   TextureStatus.revision increments when a change of the graph
                                *   was evaluated, not per key or crossfade, as other updates */
    float priority;            /**< Order in which a frame that spreads its evaluations over the
                                *   next frames evaluates out of date graphs: higher first, in
                                *   creation order among equal ones, default 0 */
    ecs_entity_t substitute;   /**< Node the graph reads as substitute_with wherever it reaches
                                *   it, except inside substitute_with: graphs of shared nodes read
                                *   a node of their own in its place, 0 for none */
    ecs_entity_t substitute_with; /**< Node read in place of substitute */
});

/** Settings of the cache of the values the texture graphs materialize, a singleton.
 *
 * Values are cached by the content hash of their node (kind, parameters, inputs and the size,
 * domain, range and window of the graph) across graphs, so an edit evaluates only the stages after
 * it, graphs share identical subgraphs and an undone edit finds the earlier value.
 *
 * Values no graph uses stay while the cache fits the budget, the least recently used evicted
 * first; values in use are never evicted, even over the budget.
 */
ECS_STRUCT(TextureGraphCache, {
    int64_t budget; /**< Bytes the cache holds at most, 0 for 256 MB: values no graph uses are
                     *   evicted while it holds more */
});

/** Settings of the files that keep the images of the texture graphs, a singleton.
 *
 * The image of a graph a script file declares is written after its first evaluation to the folder
 * texture_cache/<file> next to the file, and later loads read it instead of evaluating the graph.
 *
 * The folder keeps the hash of the code of the file, whose change removes its images. An image is
 * named by the hash of what the graph computes it from, so instances of a template share it.
 * Graphs that depend on time or sample a texture, and those of the CPU backend, are not kept.
 * The images of the TextureGens of a script file are kept the same way.
 */
ECS_STRUCT(TextureGraphFiles, {
    bool enabled; /**< Keep the images in any world, such as one that tests it; a run of
                   *   box_app_run keeps them unless App.no_texture_cache is set */
});

/** Node of a TextureGraph with a constant value */
ECS_STRUCT(TexConstant, {
    vec4 value; /**< The value */
});

/** Node of a TextureGraph whose value is the coordinates of the texel in the domain of the
 * graph, see TextureGraphDomain. On DomainWorld the scale is about the origin of the world, so
 * the patterns reading the result stay seamless across windows */
ECS_STRUCT(TexCoords, {
    float scale; /**< Factor of the coordinates, 1 when the component is added */
});

/** Node of a TextureGraph whose value on DomainWorld is the vector from a world point to the texel,
 * (x, z, 0, 0) in meters, for shapes that have a place, such as the distance to the middle of an
 * island (TexLength of it). On the other domains it is TexCoords.
 *
 * The point is subtracted in double precision, so the vector is precise near the point wherever
 * that is. Unlike TexCoords it is not relative to the window, so it is no coords input for the
 * nodes that hash absolute cells (TexNoise, TexCells, TexErosion): warp it and measure it instead.
 */
ECS_STRUCT(TexCenter, {
    double x; /**< Absolute world x of the point in meters */
    double z; /**< Absolute world z of the point in meters */
});

/** Node of a TextureGraph whose scalar value is the effect time: the seconds of the EffectClock
 * times scale plus offset, so a paused world or EffectClock shows the same image. Unless its scale is 0, it
 * makes the nodes after it and their graph animated, see TextureGraph.rate */
ECS_STRUCT(TexTime, {
    float scale;  /**< Factor of the seconds, 1 when the component is added; 0 for a constant
                   *   offset */
    float offset; /**< Added after the factor */
});

/** Node of a TextureGraph that spreads a scalar over the four channels of a vector, such as a
 * TexTime into a TexMultiply */
ECS_STRUCT(TexSplat, {
    ecs_entity_t in; /**< Scalar input node, 0 for in_value */
    float in_value;  /**< Value of in without a node */
});

/* The math nodes of a TextureGraph, one kind per operation. Each input takes a Scalar or a
 * Vector node, or its value member without one, whose first channel is the value on Scalars.
 * They output a Scalar when every input node they read is a Scalar, else a Vector with a Scalar
 * broadcast, and work per channel unless they say otherwise. */

/** Node of a TextureGraph whose value is a + b.
 *
 * @code
 * glow {
 *   uv     { nodes.Coords: {} }
 *   red    { nodes.Split: {input: uv, channel: ChannelR} }
 *   wave   { nodes.Sin: {input: red} }
 *   level  { nodes.Remap: {input: wave, from_min: -1, from_max: 1, to_min: 0.2, to_max: 0.8,
 *                          clamp: true} }
 *   tinted { nodes.Multiply: {a: level, b_value: {1, 0.5, 0.25, 1}} }
 *   lifted { nodes.Add: {a: tinted, b_value: {0.1, 0.1, 0.1, 0}} }
 *   Graph: {output: lifted}
 * }
 * @endcode
 */
ECS_STRUCT(TexAdd, {
    ecs_entity_t a; /**< First input node, 0 for a_value */
    ecs_entity_t b; /**< Second input node, 0 for b_value */
    vec4 a_value;   /**< Value of a without a node */
    vec4 b_value;   /**< Value of b without a node */
});

/** Node of a TextureGraph whose value is a - b */
ECS_STRUCT(TexSubtract, {
    ecs_entity_t a; /**< First input node, 0 for a_value */
    ecs_entity_t b; /**< Second input node, 0 for b_value */
    vec4 a_value;   /**< Value of a without a node */
    vec4 b_value;   /**< Value of b without a node */
});

/** Node of a TextureGraph whose value is a * b */
ECS_STRUCT(TexMultiply, {
    ecs_entity_t a; /**< First input node, 0 for a_value */
    ecs_entity_t b; /**< Second input node, 0 for b_value */
    vec4 a_value;   /**< Value of a without a node */
    vec4 b_value;   /**< Value of b without a node */
});

/** Node of a TextureGraph whose value is a / b, 0 where b is 0 */
ECS_STRUCT(TexDivide, {
    ecs_entity_t a; /**< Dividend input node, 0 for a_value */
    ecs_entity_t b; /**< Divisor input node, 0 for b_value */
    vec4 a_value;   /**< Value of a without a node */
    vec4 b_value;   /**< Value of b without a node */
});

/** Node of a TextureGraph whose value is min(a, b) */
ECS_STRUCT(TexMin, {
    ecs_entity_t a; /**< First input node, 0 for a_value */
    ecs_entity_t b; /**< Second input node, 0 for b_value */
    vec4 a_value;   /**< Value of a without a node */
    vec4 b_value;   /**< Value of b without a node */
});

/** Node of a TextureGraph whose value is max(a, b) */
ECS_STRUCT(TexMax, {
    ecs_entity_t a; /**< First input node, 0 for a_value */
    ecs_entity_t b; /**< Second input node, 0 for b_value */
    vec4 a_value;   /**< Value of a without a node */
    vec4 b_value;   /**< Value of b without a node */
});

/** Node of a TextureGraph whose value is a to the power b: 1 where b is 0, else 0 where a is 0
 * and where a is negative and b is not a whole number; a negative a with a whole b keeps the
 * sign of an odd power */
ECS_STRUCT(TexPower, {
    ecs_entity_t a; /**< Base input node, 0 for a_value */
    ecs_entity_t b; /**< Exponent input node, 0 for b_value */
    vec4 a_value;   /**< Value of a without a node */
    vec4 b_value;   /**< Value of b without a node */
});

/** Node of a TextureGraph whose Scalar value is the dot product of the first three channels of
 * a and b, a * b on Scalars */
ECS_STRUCT(TexDot, {
    ecs_entity_t a; /**< First input node, 0 for a_value */
    ecs_entity_t b; /**< Second input node, 0 for b_value */
    vec4 a_value;   /**< Value of a without a node */
    vec4 b_value;   /**< Value of b without a node */
});

/** Node of a TextureGraph whose Vector value is the cross product of the first three channels
 * of a and b, with 0 as the fourth */
ECS_STRUCT(TexCross, {
    ecs_entity_t a; /**< First input node, 0 for a_value */
    ecs_entity_t b; /**< Second input node, 0 for b_value */
    vec4 a_value;   /**< Value of a without a node */
    vec4 b_value;   /**< Value of b without a node */
});

/** Node of a TextureGraph whose value is mix(a, b, factor): a where factor is 0, b where it
 * is 1 */
ECS_STRUCT(TexMix, {
    ecs_entity_t a;      /**< Input node at factor 0, 0 for a_value */
    ecs_entity_t b;      /**< Input node at factor 1, 0 for b_value */
    ecs_entity_t factor; /**< Input node of the factor, 0 for factor_value */
    vec4 a_value;        /**< Value of a without a node */
    vec4 b_value;        /**< Value of b without a node */
    vec4 factor_value;   /**< Value of factor without a node */
});

/** Node of a TextureGraph whose value is its input limited to min..max */
ECS_STRUCT(TexClamp, {
    ecs_entity_t input; /**< Input node, 0 for input_value */
    ecs_entity_t min;   /**< Input node of the lower limit, 0 for min_value */
    ecs_entity_t max;   /**< Input node of the upper limit, 0 for max_value */
    vec4 input_value;   /**< Value of input without a node */
    vec4 min_value;     /**< Value of min without a node */
    vec4 max_value;     /**< Value of max without a node */
});

/** Node of a TextureGraph whose value is 1 where its input is at least edge, else 0 */
ECS_STRUCT(TexStep, {
    ecs_entity_t input; /**< Input node, 0 for input_value */
    ecs_entity_t edge;  /**< Input node of the edge, 0 for edge_value */
    vec4 input_value;   /**< Value of input without a node */
    vec4 edge_value;    /**< Value of edge without a node */
});

/** Node of a TextureGraph whose value is the smoothstep from edge0 to edge1 at its input, 0 at
 * edge0, 1 at edge1; a step at edge0 where the edges are equal */
ECS_STRUCT(TexSmoothstep, {
    ecs_entity_t input; /**< Input node, 0 for input_value */
    ecs_entity_t edge0; /**< Input node of the edge at 0, 0 for edge0_value */
    ecs_entity_t edge1; /**< Input node of the edge at 1, 0 for edge1_value */
    vec4 input_value;   /**< Value of input without a node */
    vec4 edge0_value;   /**< Value of edge0 without a node */
    vec4 edge1_value;   /**< Value of edge1 without a node */
});

/** Node of a TextureGraph whose value is abs(input) */
ECS_STRUCT(TexAbs, {
    ecs_entity_t input; /**< Input node, 0 for input_value */
    vec4 input_value;   /**< Value of input without a node */
});

/** Node of a TextureGraph whose value is -input */
ECS_STRUCT(TexNegate, {
    ecs_entity_t input; /**< Input node, 0 for input_value */
    vec4 input_value;   /**< Value of input without a node */
});

/** Node of a TextureGraph whose value is floor(input) */
ECS_STRUCT(TexFloor, {
    ecs_entity_t input; /**< Input node, 0 for input_value */
    vec4 input_value;   /**< Value of input without a node */
});

/** Node of a TextureGraph whose value is input - floor(input) */
ECS_STRUCT(TexFract, {
    ecs_entity_t input; /**< Input node, 0 for input_value */
    vec4 input_value;   /**< Value of input without a node */
});

/** Node of a TextureGraph whose value is sin(input), input in radians */
ECS_STRUCT(TexSin, {
    ecs_entity_t input; /**< Input node, 0 for input_value */
    vec4 input_value;   /**< Value of input without a node */
});

/** Node of a TextureGraph whose value is cos(input), input in radians */
ECS_STRUCT(TexCos, {
    ecs_entity_t input; /**< Input node, 0 for input_value */
    vec4 input_value;   /**< Value of input without a node */
});

/** Node of a TextureGraph whose Scalar value is the length of the first three channels of its
 * input, abs(input) on a Scalar */
ECS_STRUCT(TexLength, {
    ecs_entity_t input; /**< Input node, 0 for input_value */
    vec4 input_value;   /**< Value of input without a node */
});

/** Node of a TextureGraph whose value is the first three channels of its input scaled to length
 * 1 with the fourth kept, the sign of the input on a Scalar; 0 stays 0 */
ECS_STRUCT(TexNormalize, {
    ecs_entity_t input; /**< Input node, 0 for input_value */
    vec4 input_value;   /**< Value of input without a node */
});

/** Node of a TextureGraph whose value is its input mapped from from_min..from_max to
 * to_min..to_max, to_min where the from range is empty */
ECS_STRUCT(TexRemap, {
    ecs_entity_t input; /**< Input node, 0 for input_value */
    vec4 input_value;   /**< Value of input without a node */
    float from_min;     /**< Start of the range the input is mapped from */
    float from_max;     /**< End of the range the input is mapped from */
    float to_min;       /**< Value at from_min */
    float to_max;       /**< Value at from_max */
    bool clamp;         /**< Limit the value to the to range, default off */
});

/** Channel of a Vector */
ECS_ENUM(TextureChannel, {
    ChannelR = 0, /**< The first channel, x, the default */
    ChannelG = 1, /**< The second channel, y */
    ChannelB = 2, /**< The third channel, z */
    ChannelA = 3  /**< The fourth channel, w */
});

/** Node of a TextureGraph whose Scalar value is one channel of a Vector.
 *
 * @code
 * height {
 *   uv { nodes.Coords: {} }
 *   v  { nodes.Split: {input: uv, channel: ChannelG} }
 *   Graph: {output: v, format: GraphSingle}
 * }
 * @endcode
 */
ECS_STRUCT(TexSplit, {
    ecs_entity_t input;     /**< Vector input node, 0 for value */
    vec4 value;             /**< Value of input without a node */
    TextureChannel channel; /**< Channel of the value, default ChannelR */
});

/** Node of a TextureGraph whose Vector value has four Scalar channels. An input without a node
 * takes its value member instead.
 *
 * @code
 * swapped {
 *   uv { nodes.Coords: {} }
 *   u  { nodes.Split: {input: uv, channel: ChannelR} }
 *   v  { nodes.Split: {input: uv, channel: ChannelG} }
 *   vu { nodes.Combine: {r: v, g: u, b_value: 0, a_value: 1} }
 *   Graph: {output: vu}
 * }
 * @endcode
 */
ECS_STRUCT(TexCombine, {
    ecs_entity_t r;     /**< Scalar node of the first channel, 0 for r_value */
    ecs_entity_t g;     /**< Scalar node of the second channel, 0 for g_value */
    ecs_entity_t b;     /**< Scalar node of the third channel, 0 for b_value */
    ecs_entity_t a;     /**< Scalar node of the fourth channel, 0 for a_value */
    float r_value;      /**< Value of r without a node */
    float g_value;      /**< Value of g without a node */
    float b_value;      /**< Value of b without a node */
    float a_value;      /**< Value of a without a node */
});

/** Node of a TextureGraph that displaces coordinates: coords + (offset - 0.5) * amount.
 *
 * The offset is centred at 0.5, so a noise in 0..1 moves the coordinates by -0.5..0.5 times amount;
 * x, y and z move, w is kept.
 *
 * On DomainPlane the result keeps tiling where the offset tiles. On DomainSphere the result is
 * normalized back onto the unit sphere, so generators reading it stay seamless; where the displaced
 * point is at the origin it keeps coords.
 *
 * @code
 * warped {
 *   bumps { nodes.Multiply: {a_value: {0.5, 0.5, 0.5, 1}, b: noise} }
 *   nodes.Warp: {offset: bumps, amount_value: 0.2}
 * }
 * @endcode
 */
ECS_STRUCT(TexWarp, {
    ecs_entity_t coords;  /**< Vector input of the coordinates to displace, 0 for the coordinates
                           *   of the texel in the domain of the graph */
    ecs_entity_t offset;  /**< Vector input of the displacement centred at 0.5, 0 for
                           *   offset_value */
    ecs_entity_t amount;  /**< Scalar input of the factor of the displacement, 0 for
                           *   amount_value */
    vec4 offset_value;    /**< Value of offset without a node; the default 0 moves by -0.5 *
                           *   amount, set {0.5, 0.5, 0.5} for no displacement */
    float amount_value;   /**< Value of amount without a node, default 0: no displacement */
});

/** Node of a TextureGraph that scales, rotates and translates coordinates, in that order:
 * rotate((coords - centre) * scale) + centre + translate, w kept. The angle may come from a Scalar
 * node, so a field spins when an animated value drives it.
 *
 * On DomainPlane the centre is (0.5, 0.5, 0) and (u, v) turns from +u toward +v, ignoring axis; it
 * tiles for whole number scales and multiples of 90 degrees. On DomainSphere it turns right handed
 * about axis around the origin; scale and translate leave the unit sphere but stay seamless.
 *
 * On DomainWorld the centre is the world origin and (x, z) turns from +x toward +z, ignoring axis,
 * seamless across windows (in double precision with angle_value); an angle node turns about the
 * origin of the window instead, which is not seamless.
 *
 * @code
 * turned {
 *   nodes.Transform: {angle_value: 90, scale: {2, 2, 1}}
 * }
 * @endcode
 */
ECS_STRUCT(TexTransform, {
    ecs_entity_t coords;  /**< Vector input of the coordinates to transform, 0 for the
                           *   coordinates of the texel in the domain of the graph */
    ecs_entity_t angle;   /**< Scalar input of the rotation in degrees, 0 for angle_value */
    float angle_value;    /**< Value of angle without a node, in degrees, default 0 */
    vec3 axis;            /**< DomainSphere: axis of the rotation, normalized; 0 for +y, the
                           *   poles. Ignored on DomainPlane */
    vec3 translate;       /**< Added to the coordinates after scale and rotation */
    vec3 scale;           /**< Factor of the coordinates about the centre, {1, 1, 1} when the
                           *   component is added; whole numbers keep the plane tiling */
});

/** Most keys of a TexRamp */
#define BOX_TEXTURE_RAMP_KEYS (32)

/** Most keys of the curve of a TexCurve */
#define BOX_TEXTURE_CURVE_KEYS (32)

/** Node of a TextureGraph that maps a scalar through a color ramp to a vector, with the keys and
 * the interpolation of TextureGen.colors: the color of the first or last key outside the keys, the
 * display encoded colors mixed linearly between two keys.
 *
 * Its value is the linear color of the result with alpha 1, so a GraphColor image stores the
 * display encoded colors of the ramp as a GenAlbedo TextureGen does; without keys the input is a
 * display encoded gray.
 *
 * Editing, adding or removing keys up to BOX_TEXTURE_RAMP_KEYS changes the parameters of the graph
 * and not its structure, more keys fail the graph.
 *
 * @code
 * // height is a node whose value is a Scalar
 * albedo { nodes.Ramp: {input: height, keys: [{0, {20, 40, 90}}, {0.5, {200, 180, 120}}]} }
 * @endcode
 */
ECS_STRUCT(TexRamp, {
    ecs_entity_t input;          /**< Scalar input node, 0 for input_value */
    float input_value;           /**< Value of input without a node */
    ecs_vec(TextureGenKey) keys; /**< Keys in order of position, display encoded colors */
});

/** Node of a TextureGraph that maps a scalar through a curve of box/curve.h, the input being the
 * time: box_curve_value of the curve at the input, the input itself without keys. The span controls
 * are computed as the engine does on the CPU and the cubics evaluated per texel.
 *
 * Editing, adding or removing keys up to BOX_TEXTURE_CURVE_KEYS changes the parameters of the graph
 * and not its structure, more keys or an invalid curve (box_curve_validate) fail the graph.
 *
 * @code
 * bumps { nodes.Curve: {input: height, curve: {kind: CurveCatmullRom, keys: [{0, 0}, {1, 0.6}]}} }
 * @endcode
 */
ECS_STRUCT(TexCurve, {
    ecs_entity_t input;          /**< Scalar input node, 0 for input_value */
    float input_value;           /**< Value of input without a node */
    Curve curve;                 /**< The curve */
});

/** Node of a TextureGraph of courses of blocks or planks, as a GenBlocks layer of TextureGen makes
 * them: the same parameters and seeds give the same blocks, ids and tones.
 *
 * Its value is (mask, id, tone, random): mask 1 on a face and 0 in the joints, beveled; id the
 * random block id in 0..1 as GenBlocks gives it; tone the tone level, tone / (tones - 1), 0 with
 * fewer than two tones; random a second random number in 0..1, independent of id.
 *
 * Lengths are fractions of the width of the image, the courses repeat down v and the cuts wrap
 * along u, so it tiles over 0..1. DomainPlane only: on DomainSphere it fails the graph.
 *
 * @code
 * ashlar {
 *   blocks { nodes.Blocks: {courses: 8, per_course: 4, gap: 0.006, jitter: 0.22, stagger: 0.5,
 *                        seed: 11} }
 *   Graph: {output: blocks, format: GraphLinear}
 * }
 * @endcode
 */
ECS_STRUCT(TexBlocks, {
    ecs_entity_t coords;    /**< Vector input node of the (u, v) the blocks are evaluated at, 0
                             *   for the coordinates of the domain */
    int32_t courses;        /**< Courses down the texture, 8 when the component is added, at
                             *   least 1 */
    int32_t per_course;     /**< Blocks along a course, 4 when the component is added, at
                             *   least 1 */
    float gap;              /**< Width of the joints as a fraction of the width */
    float jitter;           /**< Random shift of each cut, up to +-jitter blocks */
    float stagger;          /**< Shift of every second course in blocks */
    float softness;         /**< Width of the bevel from a joint to the face as a fraction of the
                             *   width, 0 for a hard edge; below 0 for 1.3 times gap, -1 when
                             *   the component is added */
    int32_t tones;          /**< Number of tones a block takes, 0 for none */
    TextureGenToneOrder tone_order; /**< Order of the tones, default GenToneRandom */
    int32_t seed;           /**< Seed, as TextureGen.seed */
    int32_t layer_seed;     /**< Seed mixed with seed, as TextureGenLayer.seed */
});

/** What the value of a TexRubble node holds */
ECS_ENUM(TextureRubbleOutput, {
    RubbleStone = 0, /**< (edge, id, mask, random) of the stone of the texel, the default */
    RubbleLocal = 1  /**< (u, v, width, height): the texel in the rectangle of its stone and the
                      *   size of the stone */
});

/** Node of a TextureGraph of a rubble or ashlar wall: courses of stones of random heights and
 * lengths, some split into small stacked stones or merged into long ones, with rounded outlines.
 *
 * With output RubbleStone its value is (edge, id, mask, random): edge the distance from the texel
 * to the rounded outline of its stone, inset by half the gap, positive inside and negative in the
 * joint; id a random id of the stone in 0..1, the same over the stone; mask 1 on the stone and 0
 * in the mortar, antialiased over a texel; random a second random value of the stone. With
 * RubbleLocal it is (u, v, width, height): the texel in the rectangle of its stone in 0..1 and the
 * width and height of the stone, for noise and bulges placed per stone.
 *
 * Lengths are fractions of the width of the image. Each course gets its own height, the heights
 * adding up to 1 down v, and its own random cuts that wrap along u, so it tiles over 0..1. Two
 * nodes of the same parameters but output describe the same stones. DomainPlane only.
 *
 * @code
 * stones { nodes.Rubble: {courses: 7, per_course: 4, length_variation: 0.6, split: 0.3,
 *                         gap: 0.006, radius: 0.012, seed: 3} }
 * @endcode
 */
ECS_STRUCT(TexRubble, {
    ecs_entity_t coords;    /**< Vector input node of the (u, v) the stones are evaluated at, 0
                             *   for the coordinates of the domain */
    int32_t courses;        /**< Courses down the texture, 6 when the component is added, 1 to
                             *   BOX_TEX_RUBBLE_MAX */
    int32_t per_course;     /**< Mean stones along a course, 4 when the component is added, 1 to
                             *   BOX_TEX_RUBBLE_MAX */
    float course_variation; /**< Random spread of the course heights, 0 to 1 of the mean */
    float length_variation; /**< Random spread of the stone lengths, 0 to 1 */
    float split;            /**< Chance a stone is split into two stacked stones near its middle,
                             *   and that each of those is cut once more along u */
    float merge;            /**< Chance a joint between two stones of a course is left out,
                             *   making a long stone */
    float gap;              /**< Width of the mortar joints as a fraction of the width */
    float radius;           /**< Rounding of the corners and edges of the outline of a stone as a
                             *   fraction of the width */
    int32_t seed;           /**< Seed */
    TextureRubbleOutput output; /**< What the value holds, default RubbleStone */
});

/** Node of a TextureGraph whose Vector value is four independent uniform random values in 0..1,
 * a hash of the bits of the channels of its input as f32 (one channel for a Scalar): the same
 * input gives the same values, on the CPU and the GPU. For values per stone or cell from its id.
 *
 * @code
 * tint { nodes.Hash: {input: stone_id, seed: 4} }
 * @endcode
 */
ECS_STRUCT(TexHash, {
    ecs_entity_t input; /**< Node to hash, a Scalar or a Vector, 0 for input_value */
    vec4 input_value;   /**< Value of input without a node */
    int32_t seed;       /**< Seed */
});

/** What the x of a TexCells node measures */
ECS_ENUM(TextureCellsDistance, {
    CellsNearest = 0, /**< Distance to the nearest point (F1) in cell sizes: 0 at the point, the
                       *   default */
    CellsSecond = 1,  /**< Distance to the second nearest point (F2) in cell sizes */
    CellsEdge = 2     /**< F2 - F1 through a smoothstep over edge: 0 on the border between two
                       *   cells, 1 inside, as GenEdge */
});

/** Node of a TextureGraph with Voronoi cells of jittered lattice points: a Vector of the distance
 * of distance in x, a random id in 0..1 of the cell in y and two more random values in z and w, for
 * tones and per cell variation; each is the same over a cell and stable for a seed.
 *
 * Each point moves within its cell, back and forth at its own speed, as evolve changes, so a time
 * on evolve animates the cells continuously; 0 keeps the points where the seed puts them.
 *
 * On DomainPlane about count cells tile the image, distances in cell sizes (the root of the pixel
 * area of a cell); on DomainSphere about count 3D cells cover the unit sphere, distances in lattice
 * cells; on DomainWorld square cells of size meters never repeat, count ignored, in cell sizes.
 *
 * @code
 * stones {
 *   cells  { nodes.Cells: {count: 100, distance: CellsEdge, edge: 0.15, seed: 3} }
 *   Graph: {output: cells, width: 512}
 * }
 * @endcode
 */
ECS_STRUCT(TexCells, {
    TextureCellsDistance distance; /**< What x measures, default CellsNearest */
    int32_t count;      /**< Approximate number of cells over the domain, 64 when the
                         *   component is added, at least 1 */
    float jitter;       /**< Random shift of the points, 0 for a regular lattice with the
                         *   points at the cell centers to 1 for anywhere in their cell; 1
                         *   when the component is added */
    int32_t seed;       /**< Seed of the points and the random values of the cells */
    float edge;         /**< Width of the smoothstep of CellsEdge in cell sizes, 0.25 when the
                         *   component is added; 0 for a hard step */
    ecs_entity_t coords; /**< Vector input node of the coordinates, 0 for the coordinates of
                          *   the texel in the domain */
    ecs_entity_t evolve; /**< Scalar input node that moves the points, 0 for evolve_value */
    float evolve_value; /**< Value of evolve without a node: a point crosses its cell and back
                         *   in 1 to 2 units */
    float size;         /**< DomainWorld: edge of a cell in meters, 0 for 1 */
});

/** Node of a TextureGraph whose Scalar value is the height of raindrop ripples: rings of drops
 * that expand from random places and fade out over their lifetime, overlapping where they meet.
 * 0 is flat, a fresh ring reaches about 1; a TexNormal turns it into the normal map of rain.
 *
 * The domain is a periodic lattice of about count cells, so the image tiles. Each cell has one
 * drop per lifetime at its own phase, at a new place every cycle, which falls when a random
 * value of the cycle is below density: density 0.3 lets three in ten drops fall.
 *
 * The rings of the cells within 3 cells of the texel add up, so speed * lifetime + width should
 * stay below 3. time is the clock in seconds, usually a TexTime, making the graph animated
 * (TextureGraph.rate and interpolate). DomainPlane only: other domains fail the graph.
 *
 * @code
 * rain {
 *   time    { nodes.Time: {} }
 *   ripples { nodes.Ripples: {count: 48, time: time, density_value: 0.6} }
 *   normal  { nodes.Normal: {height: ripples, strength: 2} }
 *   Graph: {output: normal, width: 512, format: GraphLinear, rate: 30, interpolate: true}
 * }
 * @endcode
 */
ECS_STRUCT(TexRipples, {
    int32_t count;      /**< Approximate number of cells, drops per lifetime at density 1,
                         *   over the domain, 64 when the component is added, at least 1 */
    float speed;        /**< Growth of the radius of a ring in cell sizes per second, 1 when
                         *   the component is added */
    float lifetime;     /**< Seconds from the impact of a drop until its ring has faded out, 1
                         *   when the component is added; at least 0.01 */
    float width;        /**< Width of the band of a ring in cell sizes, 0.15 when the component
                         *   is added: a crest between two troughs */
    int32_t seed;       /**< Seed of the places, phases and cycles of the drops */
    ecs_entity_t coords; /**< Vector input node of the coordinates, 0 for the coordinates of
                          *   the texel in the domain */
    ecs_entity_t time;  /**< Scalar input node of the clock in seconds, 0 for time_value */
    float time_value;   /**< Value of time without a node, a still image */
    ecs_entity_t density; /**< Scalar input node of the share of drops that fall, 0 for
                           *   density_value */
    float density_value; /**< Value of density without a node: 0 no drops to 1 every drop, 1
                          *   when the component is added */
});

/** Node of a TextureGraph that blurs its input with a separable gaussian, in two passes.
 *
 * The input is a Scalar or a Vector node and the value has its type, input_value without one.
 * DomainPlane wraps, so a tiling input still tiles.
 *
 * DomainSphere wraps in longitude, scales the horizontal radius by 1/cos(latitude) and continues
 * vertical taps across a pole. On DomainWorld the radius is in meters and the input is evaluated
 * over the window grown by the radius (an apron), so adjacent windows agree on their shared edge.
 *
 * @code
 * soft { nodes.Blur: {input: noise, radius: 8} }
 * @endcode
 */
ECS_STRUCT(TexBlur, {
    ecs_entity_t input; /**< Node to blur, a Scalar or a Vector, 0 for input_value */
    vec4 input_value;   /**< Value of input without a node */
    float radius;       /**< Reach of the gaussian, three standard deviations, in texels of a 512
                         *   pixel wide image, scaled with the width so the look keeps across
                         *   resolutions (meters on DomainWorld); 0 for no blur */
});

/** Node of a TextureGraph whose Scalar value is the signed distance to the 0.5 contour of its
 * Scalar input, positive where the input is at least 0.5, limited to -range..range, in texels of a
 * 512 pixel wide image. For bands along the edge of a mask, such as beaches along a coast.
 *
 * The texels next to the contour seed a jump flood of BOX_TEX_DISTANCE_PASSES passes that reaches
 * about 1000 texels; seeds are exact up to 2^24 texels. The contour lies between texels where the
 * input crosses 0.5, so the distance is smooth; without an input node it is range or -range.
 *
 * DomainPlane wraps. DomainSphere measures along great circles: a texel of the equator is 2 pi /
 * 512 radians, the longitude wraps and the flood crosses the poles. On DomainWorld the range and
 * the distance are in meters and the input is evaluated over the window grown by the range.
 *
 * @code
 * coast { nodes.Distance: {input: land, range: 8} }
 * @endcode
 */
ECS_STRUCT(TexDistance, {
    ecs_entity_t input; /**< Scalar node whose 0.5 contour is measured, 0 for input_value */
    float input_value;  /**< Value of input without a node */
    float range;        /**< Largest distance measured, in texels of a 512 pixel wide image;
                         *   0 for a value of 0 everywhere */
});

/** Passes of a TexDistance node: the seeds, the steps of the flood and the distance */
#define BOX_TEX_DISTANCE_PASSES (12)

/** Fractal sum of the octaves of a TexNoise node */
ECS_ENUM(TextureNoiseFractal, {
    NoiseFbm = 0,    /**< Fractal brownian motion: the octaves added, the default */
    NoiseRidged = 1, /**< Ridged multifractal: each octave (offset - |noise|)^2, weighted by the
                      *   octave before it, so the detail gathers on sharp ridges */
    NoiseBillow = 2  /**< Billow: the octaves of |noise| added, round lumps with creases */
});

/** Node of a TextureGraph with gradient noise, 0..1 around 0.5 like GenNoise.
 *
 * The noise is three dimensional at coords; an evolve node moves it through a fourth dimension, so
 * it animates in place. With channels 1 it outputs a Scalar, with 3 or 4 a Vector of independent
 * noise per channel (w 1 with 3), for instance the offsets of a warp.
 *
 * On DomainPlane each octave has a whole number of cells across the image (rounded as GenNoise),
 * so it tiles; DomainSphere is seamless. On DomainWorld frequency is in cells per meter of the
 * absolute position, in double precision, so it never repeats and stays smooth far out.
 *
 * @code
 * clouds {
 *   noise { nodes.Noise: {frequency: 4, octaves: 6, fractal: NoiseBillow, seed: 3} }
 *   Graph: {output: noise, width: 1024, format: GraphSingle}
 * }
 * @endcode
 */
ECS_STRUCT(TexNoise, {
    ecs_entity_t coords;        /**< Vector node of the point, 0 for the coordinates of the
                                 *   texel in the domain of the graph */
    ecs_entity_t evolve;        /**< Scalar node of the fourth coordinate, such as a time, in
                                 *   lattice cells of the first octave, 0 for none */
    float frequency;            /**< Lattice cells per unit of coords in the first octave, 4
                                 *   when added; on the plane rounded to whole cells across, at
                                 *   least 1, and 0 makes the octave constant */
    int32_t octaves;            /**< Octaves of the fractal, 1 when the component is added,
                                 *   1 to 16 */
    float lacunarity;           /**< Frequency factor from one octave to the next, 2 when the
                                 *   component is added */
    float gain;                 /**< Amplitude factor from one octave to the next, 0.5 when
                                 *   the component is added; 0 for the first octave only */
    int32_t seed;               /**< Seed of the lattice */
    TextureNoiseFractal fractal; /**< Sum of the octaves, default NoiseFbm */
    float offset;               /**< NoiseRidged: value the ridge reaches, 1 when the component
                                 *   is added; a lower offset makes the ridges sharper and the
                                 *   valleys wider */
    int32_t channels;           /**< 1 for a Scalar, the default, 3 or 4 for a Vector */
});

/** Addressing of the texels outside a texture a TexImage samples */
ECS_ENUM(TextureAddress, {
    AddressWrap = 0, /**< The texture repeats, the default. On DomainSphere only the longitude
                      *   wraps, the rows of an equirectangular image clamp at the poles */
    AddressClamp = 1 /**< The edge texels extend */
});

/** Node of a TextureGraph whose value samples the image of a texture entity: a TexturePath, a
 * TextureGen, another TextureGraph or the texture of a Surface, bilinear between its texels.
 *
 * On DomainPlane it samples at the uv of coords, v 0 at the top; on DomainSphere at the
 * equirectangular uv of the direction of coords, so a graph of the size of an equirectangular
 * image reads it back texel by texel. A single channel image reads as (r, 0, 0, 1).
 *
 * The graph waits in LoadPending until the texture has an image, fails when it fails or
 * samples the graph back, and evaluates after a graph it samples and again when its image
 * changes. Rebinding the node to another texture compiles nothing.
 *
 * @code
 * tinted {
 *   albedo { nodes.Image: {texture: brick} }
 *   warm   { nodes.Multiply: {a: albedo, b_value: {1, 0.9, 0.8, 1}} }
 *   Graph: {output: warm, width: 512}
 * }
 * @endcode
 */
ECS_STRUCT(TexImage, {
    ecs_entity_t texture;   /**< Texture entity sampled */
    ecs_entity_t coords;    /**< Vector input node of where to sample, 0 for the coordinates
                             *   of the texel in the domain of the graph */
    TextureAddress address; /**< Texels outside the image, default AddressWrap */
    bool linear;            /**< Read the color channels as stored, default off: RGBA8 is
                             *   decoded from display encoding as color layers do, so a
                             *   GraphColor image reads as its output; R8 and HDR as stored.
                             *   A TexturePath.linear image reads as its file holds it either
                             *   way */
});

/** Node of a TextureGraph that looks up a texture entity as a 2D table by two scalars, such as
 * a biome color by height and temperature, bound as the texture of a TexImage.
 *
 * u 0..1 runs from the center of the first column of the image to the center of the last one,
 * v from the top row to the bottom row, bilinear between them and clamped outside. An input
 * without a node takes its value member instead.
 */
ECS_STRUCT(TexLut, {
    ecs_entity_t texture;   /**< Texture entity of the table */
    ecs_entity_t u;         /**< Scalar input node of the column, 0 for u_value */
    ecs_entity_t v;         /**< Scalar input node of the row, 0 for v_value */
    float u_value;          /**< Value of u without a node */
    float v_value;          /**< Value of v without a node */
    bool linear;            /**< Read the color channels as stored, see TexImage.linear */
});

/** Node of a TextureGraph whose value is the tangent space normal map of a Scalar height as
 * GenNormal stores it, for a GraphLinear output: (dx, dy, 1) normalized, as (0.5 - 0.5 x,
 * 0.5 + 0.5 y, 0.5 + 0.5 z, 1), green up the image; flat is (0.5, 0.5, 1, 1).
 *
 * dx (along u) and dy (down the image) are the central differences of the height, which is
 * materialized, times strength and the width over 512, as TextureGen does for the same height.
 *
 * On DomainSphere they follow the layout in the UV frame of a Sphere mesh (texture_graph.wgsl). On
 * DomainWorld they are the change per meter along x and z times strength, so a height in meters
 * with strength 1 gives the true slope; an apron of a texel makes adjacent windows agree.
 *
 * @code
 * relief {
 *   dir    { nodes.Coords: {} }
 *   height { nodes.Split: {input: dir, channel: ChannelG} }
 *   normal { nodes.Normal: {height: height, strength: 4} }
 *   Graph: {output: normal, width: 512, height: 256, domain: DomainSphere,
 *                  format: GraphLinear}
 * }
 * @endcode
 */
ECS_STRUCT(TexNormal, {
    ecs_entity_t height; /**< Scalar height node, 0 for height_value: flat */
    float height_value;  /**< Value of height without a node */
    float strength;      /**< Steepness, 1 when the component is added, 0 for flat, as
                          *   TextureGen.strength */
});

/** Node of a TextureGraph whose Scalar value is the magnitude of the gradient of a Scalar
 * height, length(dx, dy) in the units of TexNormal of the same strength: the tangent of the
 * tilt of its normal, 0 where flat. For masks such as rock on steep ground.
 *
 * On DomainSphere it follows the layout as TexNormal does, with the same steepness in every
 * direction up to the poles. On DomainWorld it is the tangent of the slope of a height in meters
 * with strength 1, as TexNormal. */
ECS_STRUCT(TexSlope, {
    ecs_entity_t height; /**< Scalar height node, 0 for height_value: 0 */
    float height_value;  /**< Value of height without a node */
    float strength;      /**< Factor of the differences, 1 when the component is added, 0 for
                          *   a slope of 0, as TexNormal.strength */
});

/** Node of a TextureGraph whose Vector value is the gradient of a Scalar height in the space of
 * TexCoords, pointing uphill, with the differences and units of TexSlope of the same strength: its
 * length is that TexSlope. For rims lit from a direction and curl flow fields.
 *
 * On DomainPlane it is (du, dv, 0, 0), u right and v down the image. On DomainSphere it is the 3D
 * tangent east * du + north * dn, w 0, so it takes Dot with a direction and Cross with TexCoords (a
 * field 90 degrees from uphill) as is. On DomainWorld it is (dx, dz, 0, 0) per meter. */
ECS_STRUCT(TexGradient, {
    ecs_entity_t height; /**< Scalar height node, 0 for height_value: 0 */
    float height_value;  /**< Value of height without a node */
    float strength;      /**< Factor of the differences, 1 when the component is added, 0 for
                          *   a zero vector, as TexSlope.strength */
});

/** Node of a TextureGraph whose Vector value is (convex, concave, signed, 1) of the curvature of
 * a Scalar height, its laplacian: 4 times the mean of the height on a ring of radius around the
 * texel minus the height, over the radius squared, in units of texels of a 512 pixel wide image
 * (meters on DomainWorld). It is positive in pits and negative on ridges. With c the curvature
 * times strength, convex is saturate(-c), concave saturate(c) and signed 0.5 + 0.5 * clamp(c, -1,
 * 1). For wear along edges and dirt in joints.
 *
 * The ring is read between texels at least a texel away. DomainPlane wraps, DomainSphere
 * follows great circles as TexNormal does.
 *
 * @code
 * wear { nodes.Curvature: {height: height, strength: 40, radius: 2} }
 * @endcode
 */
ECS_STRUCT(TexCurvature, {
    ecs_entity_t height; /**< Scalar height node, 0 for height_value: flat */
    float height_value;  /**< Value of height without a node */
    float strength;      /**< Factor of the curvature, 1 when the component is added */
    float radius;        /**< Radius of the ring in texels of a 512 pixel wide image, scaled
                          *   with the width (meters on DomainWorld), 1 when the component is
                          *   added */
});

/** Node of a TextureGraph whose Scalar value is the relief that running water wears into a slope,
 * about -1 in the gullies to 1 on the ridges between them: multiply it by a depth and add it to the
 * height whose gradient it was given.
 *
 * A function of the point like TexNoise, not a simulation, so DomainWorld windows agree: each
 * octave blends jittered lattice points whose waves run down the slope, the uphill gradient of the
 * height (a TexGradient); under 0.5 gullies per cell it fades to 0, so flat ground stays flat.
 *
 * The lattice has whole cells across the image on DomainPlane, as TexNoise, is in cells per meter
 * of the absolute position on DomainWorld, and reads the x and y of coords on DomainSphere.
 *
 * @code
 * relief {
 *   base    { nodes.Noise: {frequency: 0.002, octaves: 3} }
 *   base_h  { nodes.Multiply: {a: base, b_value: {400, 400, 400, 400}} }
 *   slope   { nodes.Gradient: {height: base_h} }
 *   erosion { nodes.Erosion: {slope: slope, frequency: 0.01, scale: 2} }
 *   worn    { nodes.Multiply: {a: erosion, b_value: {30, 30, 30, 30}} }
 *   height  { nodes.Add: {a: base_h, b: worn} }
 * }
 * @endcode
 */
ECS_STRUCT(TexErosion, {
    ecs_entity_t coords; /**< Vector node of the point, 0 for the coordinates of the texel in
                          *   the domain of the graph */
    ecs_entity_t slope;  /**< Vector node of the uphill gradient of the height to wear, its x
                          *   and y along those of coords, 0 for slope_value */
    vec4 slope_value;    /**< Value of slope without a node */
    float frequency;     /**< Lattice cells per unit of coords in the first octave, 4 when the
                          *   component is added; on the plane rounded to whole cells across */
    int32_t octaves;     /**< Octaves, 5 when the component is added, 1 to 8 */
    float lacunarity;    /**< Frequency factor from one octave to the next, 2 when the
                          *   component is added */
    float gain;          /**< Amplitude factor from one octave to the next, 0.5 when the
                          *   component is added */
    int32_t seed;        /**< Seed of the lattice */
    float scale;         /**< Gullies per lattice cell per unit of slope, at most one per cell
                          *   in every octave, 1 when the component is added */
    float branch;        /**< How much an octave follows the gullies of the octaves before it,
                          *   1 when the component is added, 0 for the slope alone */
});

/** Node of a TextureGraph that smears its input along the streamlines of a vector field (line
 * integral convolution), for filaments, wisps and stretched gas such as noise along a curl field.
 *
 * Each texel traces the streamline of field forward and backward over reach * clamp(length, 0, 1)
 * and takes the gaussian weighted average of input along it (three deviations at the ends as
 * TexBlur, at most BOX_TEX_FLOW_TAPS taps); the value has the type of input.
 *
 * On DomainPlane the field (x, y) is in TexCoords space and the image wraps; on DomainWorld it is
 * along world (x, z), reach in meters. On DomainSphere it is a 3D vector on the tangent plane, the
 * streak follows great circles across the seam and poles, reach in units of 2 pi / 512 radians.
 *
 * @code
 * filaments { nodes.Flow: {input: noise, field: curl, reach: 24} }
 * @endcode
 */
ECS_STRUCT(TexFlow, {
    ecs_entity_t input;  /**< Node to smear, a Scalar or a Vector, 0 for input_value */
    vec4 input_value;    /**< Value of input without a node */
    ecs_entity_t field;  /**< Vector node of the direction of the streamlines, 0 for
                          *   field_value; signed, only its direction is used, and where its
                          *   length is about 0 the texel keeps its input */
    vec4 field_value;    /**< Value of field without a node */
    ecs_entity_t length; /**< Scalar node of the factor of reach per texel, 0 for
                          *   length_value */
    float length_value;  /**< Value of length without a node, 1 when the component is added */
    float reach;         /**< Half length of the streak in texels of a 512 pixel wide image,
                          *   scaled with the width; 0 for no smear. On DomainWorld input and
                          *   field are evaluated over the window grown by it */
});

/** Node of a TextureGraph whose Scalar value is how much light of a point source reaches each texel
 * through a density field, exp(-absorption * optical depth), for nebulas lit by a star: bright rims
 * on the clumps facing it and dark tails pointing away from it.
 *
 * The optical depth integrates density from the texel toward light, in texels of a 512 pixel wide
 * image, up to the source or range, in at most steps samples, hash offset on long paths to give
 * grain, not bands. light, absorption, range and steps change parameters, not the graph structure.
 *
 * The path is a straight segment on DomainPlane, where the image wraps, and a great circle arc
 * across the seam and poles on DomainSphere, where the source texel has transmittance 1.
 * DomainWorld fails the graph, as the path has no bound.
 *
 * @code
 * shadow { nodes.Transmittance: {density: gas, light: [0.3, 0.4, 0], absorption: 0.05} }
 * @endcode
 */
ECS_STRUCT(TexTransmittance, {
    ecs_entity_t density; /**< Scalar density node, 0 for density_value */
    float density_value;  /**< Value of density without a node */
    vec3 light;           /**< Plane: uv of the source, may lie outside 0..1. Sphere: direction
                           *   of the source, normalized */
    float absorption;     /**< Factor of the optical depth, 0 for a value of 1 everywhere */
    float range;          /**< Longest path marched, in texels of a 512 pixel wide image (on
                           *   the sphere in units of 2 pi / 512 radians), 0 up to the source */
    int32_t steps;        /**< Most samples per path, 64 when the component is added, clamped
                           *   to 1..BOX_TEX_TRANSMITTANCE_STEPS */
});

/** Most samples of the path of a texel of a TexTransmittance node */
#define BOX_TEX_TRANSMITTANCE_STEPS (256)

/** Outline of a shape of a TexFootprint */
ECS_ENUM(TextureFootprintKind, {
    FootprintBox = 0,    /**< A rectangle, the default */
    FootprintEllipse = 1 /**< An ellipse */
});

/** How the top of a shape of a TexFootprint falls from its middle to its outline */
ECS_ENUM(TextureFootprintProfile, {
    FootprintFlat = 0,   /**< At height everywhere, the default */
    FootprintDome = 1,   /**< A quarter ellipse from height in the middle to rim at the outline */
    FootprintCone = 2    /**< At height inside plateau, then straight down to rim */
});

/** A shape of a TexFootprint: its outline on the ground and the height of its top */
ECS_STRUCT(TexFootprintShape, {
    vec2 center;         /**< World x and z of the middle less the origin of the node, meters */
    vec2 half;           /**< Half size along the axis and across it, meters */
    float angle;         /**< Degrees of the axis from +x toward +z */
    TextureFootprintKind kind; /**< Outline */
    TextureFootprintProfile profile; /**< Fall of the top from the middle to the outline */
    float plateau;       /**< Of a cone, the part of the radius at height, 0 to 1 */
    float height;        /**< Top of the middle above the base of the object, meters */
    float rim;           /**< Top at the outline above the base of the object of a dome or a
                          *   cone, meters */
    float base;          /**< World y of the base of the object: its lowest point */
    bool contact;        /**< The shape stands on the ground: it reaches down to the slice */
});

/** Most shapes of a TexFootprint */
#define BOX_TEX_FOOTPRINT_SHAPES (128)

/** Node of a TextureGraph on DomainWorld whose Vector value is (coverage, height, distance, base)
 * of the objects on the ground, for aprons, flattened ground, debris and drifts around them.
 *
 * Coverage is 1 under a shape in contact, antialiased over a texel; height is the top of the
 * highest shape above the base of its object; distance is the signed distance in meters to the
 * nearest shape in contact (at most range), negative under it; base is the y of its object base.
 *
 * A filter makes the engine write the shapes of entities with the tag or an ancestor with it, the
 * nearest the object, its lowest point (or ground with cut) its base; shapes within slice of it
 * touch the ground. With a range a graph packs the shapes within range of its texels.
 *
 * @code
 * fp   { nodes.Footprint: {filter: GroundContact, slice: 1.5} }
 * dist { nodes.Split: {input: fp, channel: ChannelB} }
 * @endcode
 */
ECS_STRUCT(TexFootprint, {
    ecs_entity_t filter; /**< Tag of the objects, 0 to keep shapes as they are set */
    float slice;         /**< Meters above the base of an object that a shape must reach down to
                          *   to be in contact, 1 when the component is added */
    float min_size;      /**< Least length of an outline along one of its axes in meters, 0.5
                          *   when the component is added */
    bool cut;            /**< Cut the objects at ground, false for their whole shapes */
    float ground;        /**< World y the objects are cut at with cut */
    float range;         /**< Meters the distance reaches, 0 for no limit, 64 when the component
                          *   is added; each window of a terrain can then have its own
                          *   BOX_TEX_FOOTPRINT_SHAPES of the shapes */
    double x;            /**< World x of the origin of the shapes */
    double z;            /**< World z of the origin of the shapes */
    ecs_vec(TexFootprintShape) shapes; /**< Shapes, written by the engine with a filter */
});

/** Outline of a TexAreaDistance */
ECS_ENUM(TextureShapeKind, {
    ShapePolygon = 0,    /**< A closed outline through the points, filled by the even-odd rule */
    ShapePolyline = 1,   /**< An open line through the points */
    ShapeEllipse = 2,    /**< An ellipse of half sizes half around center, turned by angle */
    ShapeRectangle = 3   /**< A rectangle of half sizes half around center, turned by angle */
});

/** Most segments of the outline of a TexAreaDistance a window of a graph holds */
#define BOX_TEX_AREA_SEGMENTS (336)

/** Node of a TextureGraph on DomainWorld whose Scalar value is the signed distance in meters to a
 * shape on the ground, negative inside: polygons, open lines, ellipses and rectangles, exact at
 * every texel, so diagonal and curved outlines have no staircase.
 *
 * With a width the shape is a band that wide along its outline: a road along an open line, a
 * moat around a polygon. An open line without a width is a line of no width, never negative.
 *
 * Each window of a graph holds the segments within range of it; beyond range from the outline the
 * distance is range, or -range inside. Curves are given as points close enough to look round.
 *
 * @code
 * lot  { nodes.AreaDistance: {kind: ShapePolygon, points: [{0, 0}, {20, 0}, {20, 12}]} }
 * road { nodes.AreaDistance: {kind: ShapePolyline, width: 4, points: [{-50, 3}, {50, -7}]} }
 * @endcode
 */
ECS_STRUCT(TexAreaDistance, {
    TextureShapeKind kind; /**< Outline */
    float width;         /**< Meters across the band along the outline, 0 for the shape itself */
    float range;         /**< Meters from the outline the distance is exact within, 64 when the
                          *   component is added */
    float angle;         /**< Degrees of the x axis of an ellipse or rectangle toward +z */
    vec2 half;           /**< Half sizes of an ellipse or rectangle along its axes */
    vec2 center;         /**< Middle of an ellipse or rectangle less the origin */
    double x;            /**< World x of the origin of the points and the center */
    double z;            /**< World z of the origin of the points and the center */
    ecs_vec(vec2) points; /**< Points of a polygon or line, x and z less the origin */
    ecs_vec(float) scales;
});

/** Most segments of the line of a TexPathValue a window of a graph holds */
#define BOX_TEX_PATH_SEGMENTS (336)

/** Node of a TextureGraph on DomainWorld whose Scalar value is a value given at the points of an
 * open line on the ground, interpolated at the point of the line nearest each texel: the height
 * of a ramp across a road.
 *
 * The values of segments whose distances differ by less than blend meters blend, so the value is
 * continuous inside a bend. Each window holds the segments within range of it; beyond range the
 * value is that of the nearest segment it holds, 0 without one.
 *
 * @code
 * ramp { nodes.PathValue: {points: [{0, 0, 2}, {20, 0, 6}, {30, 10, 6}], blend: 1} }
 * @endcode
 */
ECS_STRUCT(TexPathValue, {
    float range;         /**< Meters from the line the value is exact within, 64 when the
                          *   component is added */
    float blend;         /**< Meters of difference of distance over which the values of two
                          *   segments blend, 0 for the nearest alone */
    double x;            /**< World x of the origin of the points */
    double z;            /**< World z of the origin of the points */
    ecs_vec(vec3) points; /**< X and z of each point less the origin, then its value */
});

/** Node of a TextureGraph whose Scalar value is where wind drops sand around obstacles: in their
 * wind shadow and against their windward side, 0 to 1 (Desertscapes, Paris et al. 2019).
 *
 * A texel walks upwind over height up to reach meters: an obstacle t away and h high shelters it
 * as atan(h / t) rises from angle_min to angle_max, fading from length_min * h to length_max * h.
 * With distance it shelters only where taper * t deep, so tails narrow to a point.
 *
 * A pile of windward forms up to windward_reach upwind of an obstacle. Obstacles under
 * height_min are ignored, texels inside one are 0. On DomainWorld the inputs are evaluated over
 * the window grown by reach; on DomainPlane meters are texels of a 512 pixel wide image.
 *
 * @code
 * lee { nodes.WindShadow: {height: fp_height, distance: fp_dist, direction: [0.94, 0.34]} }
 * @endcode
 */
ECS_STRUCT(TexWindShadow, {
    ecs_entity_t height; /**< Scalar node of the height of the obstacles above the ground in
                          *   meters, 0 for height_value */
    float height_value;  /**< Value of height without a node */
    ecs_entity_t distance; /**< Scalar node of the signed distance to the obstacles in meters,
                          *   negative inside, 0 for no taper */
    vec2 direction;      /**< World x and z the wind blows toward, normalized, (1, 0) when the
                          *   component is added */
    float angle_min;     /**< Degrees above the texel at which an obstacle starts to shelter
                          *   it, 5 when the component is added */
    float angle_max;     /**< Degrees at which it shelters it fully, 15 when the component is
                          *   added */
    float length_min;    /**< Heights of an obstacle behind it where its shadow starts to fade,
                          *   1.5 when the component is added */
    float length_max;    /**< Heights of an obstacle behind it where its shadow ends, 4.5 when
                          *   the component is added */
    float taper;         /**< Meters an obstacle must be deep per meter downwind, 0.3 when the
                          *   component is added; 0 keeps the full width */
    float reach;         /**< Meters walked upwind, 64 when the component is added */
    float height_min;    /**< Least height of an obstacle in meters, 1 when the component is
                          *   added */
    float windward;      /**< Strength of the pile against the windward side, 0.6 when the
                          *   component is added; 0 for none */
    float windward_reach; /**< Meters upwind of an obstacle the pile reaches, 8 when the
                          *   component is added */
});

/** Most steps of the walk of a texel of a TexWindShadow node */
#define BOX_TEX_WIND_SHADOW_STEPS (512)

/** Most taps on each side of the streak of a TexFlow node */
#define BOX_TEX_FLOW_TAPS (32)

/** Most courses and most stones along a course of a TexRubble node */
#define BOX_TEX_RUBBLE_MAX (256)

/** Most inputs of a node kind */
#define BOX_TEXTURE_NODE_INPUTS (4)

/** Most parameters of a node kind */
#define BOX_TEXTURE_NODE_PARAMS (16)

/** Most bytes of the parameters of a node kind in the parameter buffer */
#define BOX_TEXTURE_NODE_PARAM_BYTES (64)

/** Most vec4s of the array parameter of a node kind */
#define BOX_TEXTURE_NODE_ARRAY_MAX (1024)

/** Flag of a node kind that reads its inputs at other texels, so they are materialized */
#define BOX_TEXTURE_NODE_NEIGHBOURHOOD (1u << 0)

/** Flag of a node kind whose value depends on time */
#define BOX_TEXTURE_NODE_ANIMATED (1u << 1)

/** Flag of a node kind that works on DomainPlane only, failing a graph on DomainSphere or
 * DomainWorld */
#define BOX_TEXTURE_NODE_PLANE (1u << 2)

/** Flag of a node kind that samples a texture entity, set by box_texture_node_register for a
 * kind with a texture member (box_texture_node_desc_t.texture) */
#define BOX_TEXTURE_NODE_SAMPLES (1u << 3)

/** Flag of an animated node kind whose first parameter is an f32 factor of the time: a node
 * whose factor is 0 does not depend on time and is not animated */
#define BOX_TEXTURE_NODE_TIME_SCALE (1u << 4)

/** Flag of a node kind with a window function (box_texture_node_desc_t.window), set by
 * box_texture_node_register */
#define BOX_TEXTURE_NODE_WINDOW (1u << 5)

/** Most vec4 elements the window function of a node kind writes */
#define BOX_TEXTURE_NODE_WINDOW_MAX (16)

/** Most passes of a node kind */
#define BOX_TEXTURE_NODE_PASSES (16)

/** An input port of a node kind, as TextureNodeKind lists it */
ECS_STRUCT(TextureNodePort, {
    const char *name;      /**< Member of the ecs_entity_t of the input node */
    TextureValueType type; /**< Type the input node must output */
    bool fallback;         /**< The input has a constant member used without a node */
    const char *value;     /**< Name of that constant member, NULL without one */
    bool coords;           /**< Without a node the input is the coordinates of the texel */
});

/** A parameter of a node kind, as TextureNodeKind lists it */
ECS_STRUCT(TextureNodeParam, {
    const char *name;   /**< Member copied into the parameter buffer */
    int32_t offset;     /**< Byte offset in the parameters of a node */
    int32_t size;       /**< Bytes, 4 to 16, 4 for a bool */
});

/** Description of a node kind, set by the engine on the component entity of each registered
 * kind so tools can list kinds and check connections from the world */
ECS_STRUCT(TextureNodeKind, {
    int32_t id;              /**< Id of the kind in the compiled graphs, from 1 */
    TextureValueType output; /**< Type of the value of the node */
    int32_t input_count;     /**< Inputs in inputs */
    TextureNodePort inputs[4]; /**< The BOX_TEXTURE_NODE_INPUTS inputs, in order */
    int32_t param_count;     /**< Parameters in params */
    TextureNodeParam params[16]; /**< The BOX_TEXTURE_NODE_PARAMS parameters, in order */
    int32_t param_size;      /**< Bytes of the parameters of a node, a multiple of 16 */
    const char *array;       /**< Member of the array parameter, NULL for none */
    int32_t array_max;       /**< Most elements of the array parameter */
    int32_t array_header;    /**< Byte offset in the parameters of the vec4u of the array:
                              *   (vec4 index of its first element in the parameter buffer,
                              *   element count, 0, 0) */
    int32_t types_offset;    /**< Byte offset of the types word of a kind with a TexAny input,
                              *   see box_texture_node_desc_t, -1 without */
    const char *function;    /**< Name of the WGSL function of the node */
    bool neighbourhood;      /**< The node reads its inputs at other texels */
    bool animated;           /**< The node depends on time */
    bool plane;              /**< The node works on DomainPlane only */
    int32_t passes;          /**< Passes that compute the value, 1 for most kinds */
    const char *texture;     /**< Member of the texture entity a node samples, NULL for a kind
                              *   that samples none */
});

/** Kind of the scalar elements of a parameter of a node kind */
typedef enum box_texture_param_kind_t {
    BOX_TEXTURE_PARAM_F32 = 0, /**< float elements, f32 in WGSL */
    BOX_TEXTURE_PARAM_I32 = 1, /**< int32_t elements, such as an enum, i32 in WGSL */
    BOX_TEXTURE_PARAM_U32 = 2, /**< uint32_t elements, u32 in WGSL */
    BOX_TEXTURE_PARAM_BOOL = 3 /**< A bool of size 1, a u32 of 0 or 1 in WGSL */
} box_texture_param_kind_t;

/** An input of a node kind: an ecs_entity_t member of its component */
typedef struct box_texture_node_input_t {
    const char *name;           /**< Name of the member, NULL ends the list */
    ecs_size_t offset;          /**< Offset of the ecs_entity_t member */
    TextureValueType type;      /**< Type the input node must output */
    const char *value;          /**< Name of the constant member used without a node, a float
                                 *   for TexScalar or a vec4 for TexVector and TexAny, NULL for
                                 *   none */
    ecs_size_t value_offset;    /**< Offset of that member */
    bool coords;                /**< A TexVector input without value: without a node it is the
                                 *   coordinates of the texel in the domain of the graph */
} box_texture_node_input_t;

/** A parameter of a node kind: a member copied into the parameter buffer */
typedef struct box_texture_node_param_t {
    const char *name;           /**< Name of the member, NULL ends the list */
    ecs_size_t offset;          /**< Offset of the member */
    ecs_size_t size;            /**< Bytes of the member: 4, 8, 12 or 16, 1 for
                                 *   BOX_TEXTURE_PARAM_BOOL */
    box_texture_param_kind_t kind; /**< Kind of its elements */
} box_texture_node_param_t;

/** Pack the elements of the array parameter of a node into the parameter buffer.
 *
 * @param node The node component
 * @param origin With box_texture_node_array_t.area on DomainWorld the world x and z of the first
 * texel of the window, else NULL
 * @param area With origin the world x and z of the first and last texel the graph evaluates, its
 * window and apron; else NULL, the elements at most max
 * @param max Most elements out takes
 * @param out Receives stride vec4s of 32 bit words per element, zeroed before the call
 * @param count Receives the number of elements written
 * @return Why the elements are invalid, freed with ecs_os_free, NULL when they are valid
 */
typedef char* (*box_texture_node_pack_t)(
    const void *node,
    const double *origin,
    const double *area,
    int32_t max,
    uint32_t *out,
    int32_t *count);

/** The array parameter of a node kind: the elements of an ecs_vec_t member, a variable number
 * of values such as the keys of a ramp.
 *
 * A node reserves max vec4 elements after its input constants: the count changes parameter bytes,
 * not the graph structure; more fail the graph unless pack takes the area. A vec4u after the
 * parameters (TextureNodeKind.array_header) holds the first box_texgraph_params index and count.
 */
typedef struct box_texture_node_array_t {
    const char *name;           /**< Name of the ecs_vec_t member, NULL for none */
    ecs_size_t offset;          /**< Offset of the ecs_vec_t member */
    ecs_size_t size;            /**< Bytes of an element, copied into its vec4s without pack,
                                 *   4 to 16 * stride */
    int32_t max;                /**< Most elements, max * stride at most
                                 *   BOX_TEXTURE_NODE_ARRAY_MAX */
    box_texture_node_pack_t pack; /**< Writes the elements, NULL to copy them */
    int32_t stride;             /**< vec4s of an element, 0 for 1 */
    bool area;                  /**< pack takes the area a graph on DomainWorld evaluates and
                                 *   writes at most max of the elements, of any number */
} box_texture_node_array_t;

/** Type of the value of a node of a kind whose output is TexAny.
 *
 * The default, without a function or when it returns TexAny, is a Vector when an input node
 * is a Vector, else a Scalar when one is a Scalar, else a Vector.
 *
 * @param node The node component
 * @param inputs Type of the node of each input in order, TexAny for an input without a node
 * @return The type, or TexAny for the default
 */
typedef TextureValueType (*box_texture_node_type_t)(
    const void *node,
    const TextureValueType *inputs);

/** Write the elements of a node that depend on the window of a graph on DomainWorld, such as
 * the lattice cell of the origin of the window, computed in double precision.
 *
 * @param node The node component
 * @param origin World x and z of the origin of the window in meters
 * @param out Receives the window_size vec4 elements of 32 bit words, zeroed before the call
 */
typedef void (*box_texture_node_window_t)(
    const void *node,
    const double origin[2],
    uint32_t *out);

/** Get how far a node of a neighbourhood kind reads its inputs on DomainWorld: the graph is
 * evaluated over its window grown by the sum of the reaches along its deepest path (an apron),
 * so adjacent windows agree on their shared edge.
 *
 * @param node The node component
 * @param texel Meters between neighbouring texels, the smaller of x and z
 * @return Texels the node reads away from a texel, all its passes together; a negative value
 * fails a graph on DomainWorld, for a node whose reach has no bound
 */
typedef float (*box_texture_node_reach_t)(
    const void *node,
    float texel);

/** Description of a node kind for box_texture_node_register.
 *
 * The WGSL function fn name(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f of the
 * parameter bytes p, the input values i (a scalar in x, the constant without a node) and the
 * coordinates returns the value of the node, a scalar in x.
 *
 * The members list the extra arguments a kind gets.
 */
typedef struct box_texture_node_desc_t {
    ecs_entity_t component;     /**< Component of the nodes of the kind */
    TextureValueType output;    /**< Type of the value of the node, TexAny when it follows the
                                 *   inputs */
    box_texture_node_type_t output_type; /**< Type of a node of a kind whose output is TexAny,
                                          *   NULL for the default */
    box_texture_node_input_t inputs[BOX_TEXTURE_NODE_INPUTS]; /**< Inputs in order
                                 *
                                 *   A TexAny input gives the function a u32 after the last
                                 *   parameter, 4 byte aligned: bit j for a Scalar node at input j,
                                 *   4 + j for a Vector node; it broadcasts a Scalar input itself */
    box_texture_node_param_t params[BOX_TEXTURE_NODE_PARAMS]; /**< Parameters in order */
    box_texture_node_array_t array; /**< Array parameter, name NULL for none; the function
                                 *   reads its elements from box_texgraph_params at the index in its
                                 *   header (box_texture_node_array_t) */
    const char *function;       /**< Name of the WGSL function */
    const char *source;         /**< WGSL source that defines the function, NULL to read it
                                 *   from file */
    const char *file;           /**< WGSL file that defines the function when source is NULL,
                                 *   located as engine shaders are, read when a graph first
                                 *   uses the kind and again when it changes */
    uint32_t flags;             /**< BOX_TEXTURE_NODE_NEIGHBOURHOOD, BOX_TEXTURE_NODE_ANIMATED,
                                 *   BOX_TEXTURE_NODE_TIME_SCALE, BOX_TEXTURE_NODE_PLANE
                                 *
                                 *   The function of a neighbourhood kind also gets texel: vec2i,
                                 *   then t0: texture_2d<f32>, ... per input */
    int32_t passes;             /**< Passes of the function, 0 for 1, at most
                                 *   BOX_TEXTURE_NODE_PASSES; more than one makes the kind a
                                 *   neighbourhood kind
                                 *
                                 *   Its function gets pass_index: u32 and prev: texture_2d<f32>
                                 *   (the pass before, 1x1 zero in pass 0) between texel and t0;
                                 *   the last pass is the value of the node */
    const char *texture;        /**< ecs_entity_t member of the texture entity a node
                                 *   samples, NULL for none; which entity it is only binds the
                                 *   image, it is not part of the structure of the graph
                                 *
                                 *   The function gets that texture_2d<f32> last, read with
                                 *   box_texgraph_sample */
    ecs_size_t texture_offset;  /**< Offset of that member */
    const char *linear;         /**< Name of a bool member that reads the color channels of
                                 *   the texture as stored instead of decoded from display
                                 *   encoding, NULL to always decode them */
    ecs_size_t linear_offset;   /**< Offset of that member */
    box_texture_node_window_t window; /**< Writes the elements of a node for the window of a
                                 *   graph on DomainWorld, NULL for none
                                 *
                                 *   The function then gets window: u32 after coords, the vec4
                                 *   index of those elements in box_texgraph_params, 0 on the
                                 *   other domains */
    int32_t window_size;        /**< vec4 elements window writes, 1 to
                                 *   BOX_TEXTURE_NODE_WINDOW_MAX */
    box_texture_node_reach_t reach; /**< Reach of a node of a neighbourhood kind on
                                 *   DomainWorld, NULL for one texel per pass */
} box_texture_node_desc_t;

/** Register a node kind, or replace the kind of a component registered before; the graphs
 * that use it build again. box.texture registers the built in kinds this way.
 *
 * @param world The world, with box.texture imported
 * @param desc The kind
 * @return The id of the kind, 0 when the description is invalid
 */
int32_t box_texture_node_register(
    ecs_world_t *world,
    const box_texture_node_desc_t *desc);

/** Outcome of the loads of a TexturePath, a TextureGen or a TextureGraph, written by the
 * engine and read only for applications. LoadReady means Texture holds the size of the image
 * of the last load, and revision increments when the image changed. */
typedef LoadStatus TextureStatus;
extern ECS_COMPONENT_DECLARE(TextureStatus);

/** Layout of the texels of the CPU copy of a texture image, see TextureReadback */
ECS_ENUM(TextureReadbackFormat, {
    ReadbackNone = 0,     /**< No copy */
    ReadbackR8 = 1,       /**< One byte per texel, read as (r / 255, 0, 0, 1): GraphSingle and
                           *   GenHeight images */
    ReadbackRGBA8 = 2,    /**< Four bytes per texel as stored, read as 0..1: GraphColor,
                           *   GraphLinear, TexturePath and TextureGen images */
    ReadbackR32Float = 3, /**< One float per texel, read as (r, 0, 0, 1): GraphFloat images */
    ReadbackRGBA32Float = 4, /**< Four floats per texel: GraphFloat4 images */
    ReadbackRGBA16Float = 5 /**< Four half floats per texel: GraphHdr images */
});

/** CPU copy of the image of a texture entity (TextureGraph, TextureGen, TexturePath or
 * TexturePixels) that the engine keeps up to date: after every new revision it copies the image to
 * the CPU without waiting for the GPU, and writes TextureReadbackStatus when the copy arrives.
 *
 * Read it with box_texture_readback_sample, box_texture_readback_texel or box_texture_readback, or
 * from script with box.texture.sample. Removing the component or deleting the texture frees the
 * copy.
 *
 * The image of a TextureGraph is read back from the GPU backend, so it gets a copy only with that
 * backend; images made on the CPU are copied from their pixels.
 *
 * @code
 * Heights: {
 *   TextureGraph: {output: height, domain: DomainWorld, format: GraphFloat}
 *   TextureReadback: {}
 * }
 * @endcode
 */
ECS_STRUCT(TextureReadback, {
    int32_t level; /**< Mip level of the copy: each level halves the width and the height,
                    *   averaging 2 x 2 texels; 0 for the image as it is */
    bool keep;     /**< Keep the previous copy readable until the copy of a new revision
                    *   arrives, default true; when false there is no copy in between */
});

/** State of the CPU copy of a TextureReadback, written by the engine and read only for
 * applications */
ECS_STRUCT(TextureReadbackStatus, {
    int32_t revision;             /**< Revision of the image the copy is of, which increments
                                   *   with every new image of the texture, 0 for none */
    int32_t width;                /**< Width of the copy in texels */
    int32_t height;               /**< Height of the copy in texels */
    TextureReadbackFormat format; /**< Layout of the texels of the copy */
    bool ready;                   /**< A copy can be read */
});

/** A CPU copy of a texture image, see TextureReadback */
typedef struct box_texture_copy_t {
    const void *data;             /**< Texels in rows from the top row, tightly packed in
                                   *   format, NULL for none */
    int32_t width;                /**< Width in texels */
    int32_t height;               /**< Height in texels */
    TextureReadbackFormat format; /**< Layout of the texels */
    int32_t revision;             /**< Revision of the image the copy is of */
} box_texture_copy_t;

/** Get the bytes of a texel of a copy format.
 *
 * @param format The format
 * @return Bytes per texel, 0 for ReadbackNone
 */
int32_t box_texture_copy_texel_size(
    TextureReadbackFormat format);

/** Read a texel of a copy as four floats: floats as stored, 8 bit channels as 0..1, a single
 * channel as (r, 0, 0, 1).
 *
 * @param copy The copy
 * @param x Column, clamped to the image
 * @param y Row from the top, clamped to the image
 * @param out Receives the value
 * @return Whether the copy has texels, out is zero when not
 */
bool box_texture_copy_texel(
    const box_texture_copy_t *copy,
    int32_t x,
    int32_t y,
    float out[4]);

/** Sample a copy bilinearly by uv: u from the left edge (0) to the right edge (1), v from the
 * top edge to the bottom edge, so the center of texel (x, y) is at ((x + 0.5) / width,
 * (y + 0.5) / height).
 *
 * @param copy The copy
 * @param u Horizontal coordinate
 * @param v Vertical coordinate
 * @param address Texels outside the image: AddressWrap repeats it, AddressClamp extends the
 * edge texels
 * @param out Receives the value, as box_texture_copy_texel
 * @return Whether the copy has texels, out is zero when not
 */
bool box_texture_copy_sample(
    const box_texture_copy_t *copy,
    float u,
    float v,
    TextureAddress address,
    float out[4]);

/** Get the CPU copy of the image of a texture entity with a TextureReadback.
 *
 * @param world The world
 * @param texture The texture entity
 * @param out Receives the copy, which stays valid until the next frame
 * @return Whether a copy is ready
 */
bool box_texture_readback(
    const ecs_world_t *world,
    ecs_entity_t texture,
    box_texture_copy_t *out);

/** Read a texel of the CPU copy of a texture entity, see box_texture_copy_texel.
 *
 * @param world The world
 * @param texture The texture entity, with a TextureReadback
 * @param x Column, clamped
 * @param y Row from the top, clamped
 * @param out Receives the value
 * @return Whether a copy is ready, out is zero when not
 */
bool box_texture_readback_texel(
    const ecs_world_t *world,
    ecs_entity_t texture,
    int32_t x,
    int32_t y,
    float out[4]);

/** Sample the CPU copy of a texture entity bilinearly by uv, see box_texture_copy_sample.
 *
 * @param world The world
 * @param texture The texture entity, with a TextureReadback
 * @param u Horizontal coordinate, 0 at the left edge
 * @param v Vertical coordinate, 0 at the top edge
 * @param address AddressWrap or AddressClamp
 * @param out Receives the value
 * @return Whether a copy is ready, out is zero when not
 */
bool box_texture_readback_sample(
    const ecs_world_t *world,
    ecs_entity_t texture,
    float u,
    float v,
    TextureAddress address,
    float out[4]);

/** Preview of the value of a node of a TextureGraph, which a tool such as tools/texgraph sets
 * on a node entity to see it. With the GPU backend the engine reads the value of the node back
 * at most rate times per second, scales it down to size and writes TextureNodePreviewStatus.
 *
 * Removing it stops the readbacks and removes the status. A node that no graph reaches has no
 * value to read, so it gets no status.
 */
ECS_STRUCT(TextureNodePreview, {
    int32_t size; /**< Largest dimension of the preview in pixels, 0 for 128 */
    float rate;   /**< Most readbacks per second, 0 for 4 */
});

/** Preview of a node written by the engine for its TextureNodePreview, read only for
 * applications: an opaque RGBA8 PNG of its value as the image of its graph would store it, a
 * scalar in gray. It is encoded again only when the value changed. */
ECS_STRUCT(TextureNodePreviewStatus, {
    int32_t width;    /**< Width of the preview in pixels */
    int32_t height;   /**< Height of the preview in pixels */
    int32_t revision; /**< Previews encoded, it increments when the value changed */
    char *png;        /**< The PNG file in base64 */
});

/** Statistics of the evaluation of the texture graphs on the GPU backend, a singleton the
 * engine writes when they change, read only for applications */
ECS_STRUCT(TextureGraphStats, {
    int32_t graphs;      /**< Texture graphs alive on the backend */
    int32_t programs;    /**< Generated stage programs alive, shared by graphs of one structure */
    int32_t evaluations; /**< Evaluations of texture graphs recorded */
    int32_t dispatches;  /**< Stage dispatches recorded */
    int64_t texels;      /**< Texels the stage dispatches computed */
    double gpu_ms;       /**< GPU time of the evaluations measured, 0 without timestamp
                          *   queries */
    int32_t timed;       /**< Packets of evaluations whose GPU time gpu_ms holds */
    int64_t pool_bytes;  /**< Bytes of the pooled intermediate textures now */
    int64_t key_bytes;   /**< Bytes of the key images of the interpolated graphs now, two per
                          *   graph, see TextureGraph.interpolate */
    int32_t blends;      /**< Crossfades of key images into the image of an interpolated
                          *   graph recorded */
    int32_t reads;       /**< Readbacks delivered, previews included */
    int32_t previews;    /**< Nodes with a TextureNodePreview */
});

/** Register the box.texture module.
 *
 * @param world The world
 */
void BoxTextureImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
