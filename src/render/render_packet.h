/**
 * @file render/render_packet.h
 * @brief Constants and types of render packets, their resources and the backend interface.
 *
 * Included by render.h, which declares the functions that build and consume the packets.
 */

#ifndef BOX_RENDER_PACKET_H
#define BOX_RENDER_PACKET_H

#include <box.h>
#include "../terrain/frame_budget.h"

/** Byte alignment of every block in the data of a packet */
#define BOX_RENDER_DATA_ALIGN (16)

/** The engine shaders: X(id, name, file, defines) for each, the shader BOX_RENDER_SHADER_id
 * named name under the builtin scope of box.shader, preprocessed from etc/shaders/file.wgsl with
 * the macros defines (NULL for none).
 *
 * Their handles follow the order of the rows from 1; the blit shader is sent right away, the
 * others once a packet uses them (box_render_packet_use).
 */
#define BOX_RENDER_SHADERS(X) \
    /** The engine shader that scales a scene texture to the presented image */ \
    X(BLIT, "blit", "blit", NULL) \
    /** The engine compute shader that scatters changed instances into slots */ \
    X(SCATTER, "scatter", "scatter", NULL) \
    /** The engine compute shader that places the instances of the mover pages in \
     * the world from their transforms relative to their movers */ \
    X(COMPOSE, "compose", "compose", NULL) \
    /** The engine compute shader that assigns the lights of a view to clusters */ \
    X(CLUSTER, "cluster", "cluster", NULL) \
    /** The engine shader that draws the casters into the cascades of a view */ \
    X(SHADOW, "shadow", "shadow", NULL) \
    /** The variant of the shadow shader that clips the octants of the point light \
     * tiles with clip distances, compiled only by a device with that feature */ \
    X(SHADOW_CLIP, "shadow_clip", "shadow", "BOX_SHADOW_CLIP_DISTANCES") \
    /** The engine compute shader that culls the instances of a view */ \
    X(CULL, "cull", "cull", NULL) \
    /** The engine compute shader that marks the receiver masks of the cascades of a view */ \
    X(RECEIVERS, "receivers", "receivers", NULL) \
    /** The engine shader of the forward pass that draws the 2D shapes */ \
    X(SHAPE2D, "shape2d", "shape2d", NULL) \
    /** The engine shader of the resolve passes of the effect chains, which apply their \
     * pointwise steps and write the effect output */ \
    X(RESOLVE, "resolve", "resolve", NULL) \
    /** The engine compute shader that measures and adapts the exposure */ \
    X(EXPOSURE, "exposure", "exposure", NULL) \
    /** The engine shader of the bloom passes */ \
    X(BLOOM, "bloom", "bloom", NULL) \
    /** The engine shader of the SMAA passes */ \
    X(SMAA, "smaa", "smaa", NULL) \
    /** The engine shader of the FXAA pass */ \
    X(FXAA, "fxaa", "fxaa", NULL) \
    /** The engine shader of the chromatic aberration pass */ \
    X(CHROMATIC_ABERRATION, "chromatic_aberration", "chromatic_aberration", NULL) \
    /** The engine shader of the depth of field passes */ \
    X(DEPTH_OF_FIELD, "depth_of_field", "depth_of_field", NULL) \
    /** The engine shader of the ambient occlusion (Gtao) passes */ \
    X(GTAO, "gtao", "gtao", NULL) \
    /** The engine compute shader that projects probe captures onto SH */ \
    X(BAKE, "bake_sh", "bake_sh", NULL) \
    /** The engine compute shader of the atmosphere lookup tables */ \
    X(ATMOSPHERE, "atmosphere", "atmosphere", NULL) \
    /** The engine compute shader that turns environment images into cubemaps */ \
    X(ENVIRONMENT, "environment", "environment", NULL) \
    /** The engine compute shader that ages, moves and spawns particles */ \
    X(PARTICLE_SIM, "particle_sim", "particle_sim", NULL) \
    /** The engine shader that draws particles */ \
    X(PARTICLE_DRAW, "particle_draw", "particle_draw", NULL) \
    /** The engine compute shader that culls the particles of a view */ \
    X(PARTICLE_CULL, "particle_cull", "particle_cull", NULL) \
    /** The engine compute shader that places the grass blades of a view */ \
    X(GRASS_PLACE, "grass_place", "grass_place", NULL) \
    /** The engine shader that places the instances of pcg.Area entities */ \
    X(PCG_PLACE, "pcg_place", "pcg_place", NULL) \
    /** The engine shader that draws the grass blades */ \
    X(GRASS, "grass", "grass", NULL) \
    /** The engine shader that blurs the opaque snapshot of transmission */ \
    X(TRANSMISSION, "transmission", "transmission", NULL) \
    /** The engine shader that builds the mip pyramid of the planar reflections */ \
    X(PLANAR, "planar", "planar", NULL) \
    /** The engine compute shader that steps the fields of WaterRipples */ \
    X(WATER_RIPPLES, "water_ripples", "water_ripples", NULL) \
    /** The engine compute shader that generates, evolves and inverse FFTs the \
     * spectra of WaterSpectrum */ \
    X(WATER_SPECTRUM, "water_spectrum", "water_spectrum", NULL) \
    /** The engine shader that copies an impostor frame into its atlas, dilating \
     * the colors of the covered texels into the empty ones */ \
    X(IMPOSTOR, "impostor", "impostor", NULL) \
    /** The engine shader that lights the froxel grid of the fog volumes of a view, \
     * integrates it and applies it */ \
    X(FOG_VOLUME, "fog_volume", "fog_volume", NULL) \
    /** The engine shader that raymarches the atmosphere shells of the planets of a \
     * view */ \
    X(PLANET_ATMOSPHERE, "planet_atmosphere", "planet_atmosphere", NULL) \
    /** The engine shader that draws the stars of the StarFields of a view */ \
    X(STAR_FIELD, "star_field", "star_field", NULL) \
    /** The engine shader that fogs the background of a view with the fog of the sectors \
     * it is seen through and with its height fog */ \
    X(HEIGHT_FOG, "height_fog", "height_fog", NULL) \
    /** The engine shader that draws the infinite grid of the debug pass of a view */ \
    X(DEBUG_GRID, "debug_grid", "debug_grid", NULL) \
    /** The engine shader that draws the wireframe of the debug pass of a view */ \
    X(DEBUG_WIRE, "debug_wire", "debug_wire", NULL) \
    /** The engine shader that draws the light and reflection probes of the debug \
     * pass of a view */ \
    X(DEBUG_PROBES, "debug_probes", "debug_probes", NULL) \
    /** The engine shader that draws the overdraw heat map of the debug pass of a \
     * view */ \
    X(DEBUG_OVERDRAW, "debug_overdraw", "debug_overdraw", NULL) \
    /** The engine shader that draws the boxes of the spatial index trees of the \
     * debug pass of a view */ \
    X(DEBUG_BVH, "debug_bvh", "debug_bvh", NULL) \
    /** The engine shader that draws the frozen camera of the debug pass of a view */ \
    X(DEBUG_FRUSTUM, "debug_frustum", "debug_frustum", NULL) \
    /** The engine shader that draws the cascades of the debug pass of a view */ \
    X(DEBUG_CASCADES, "debug_cascades", "debug_cascades", NULL) \
    /** The engine shader that draws the outline of the entities of a view over its \
     * image (ViewOutline) */ \
    X(OUTLINE, "outline", "outline", NULL) \
    /** The engine compute shader that samples the ground of a scene around the render \
     * origin into its ground map (gpu_ground.c) */ \
    X(GROUND_MAP, "ground_map", "ground_map", NULL) \
    /** The engine shader of the passes that resolve the biome of the terrain tiles into \
     * their control (gpu_terrain_resolve.c) */ \
    X(TERRAIN_RESOLVE, "terrain_resolve", "terrain_resolve", NULL) \
    /** The engine shader of the passes that compress the slices of the palette arrays \
     * into blocks and that decode them for tests (gpu_blend_array.c) */ \
    X(PALETTE_ENCODE, "palette_encode", "palette_encode", NULL) \
    /** The shared code of the texture graph stages, which the GPU backend puts in \
     * front of the stages it generates instead of compiling it alone */ \
    X(TEXTURE_GRAPH, "texture_graph", "texture_graph", NULL) \
    /** The engine shader that bakes the cookie of the clouds of a CloudLayer \
     * (gpu_cookie.c) */ \
    X(CLOUD_COOKIE, "cloud_cookie", "cloud_cookie", NULL)

/** Declare the handle of an engine shader of BOX_RENDER_SHADERS */
#define BOX_RENDER_SHADER_HANDLE(id, name, file, defines) BOX_RENDER_SHADER_##id,

/** Handles of the engine shaders, BOX_RENDER_SHADER_FIRST and up are application shaders */
typedef enum box_render_shader_handle_t {
    BOX_RENDER_SHADER_NONE,         /**< No shader */
    BOX_RENDER_SHADERS(BOX_RENDER_SHADER_HANDLE) /**< The engine shaders */
    BOX_RENDER_SHADER_BUILTIN_END,  /**< One past the last engine shader */
    BOX_RENDER_SHADER_WORDS = (BOX_RENDER_SHADER_BUILTIN_END + 63) / 64 /**< 64 bit words of a
                                     *   mask with a bit per engine shader */
} box_render_shader_handle_t;

#undef BOX_RENDER_SHADER_HANDLE

/** Projected size in pixels below which a capture of a camera without a view culls */
#define BOX_RENDER_CULL_MIN_DIMENSION (1.0f)

/** Cascades of the shadow map of a view at most */
#define BOX_RENDER_SHADOW_CASCADES (4)

/** First shader handle of the variants of the mesh shader (etc/shaders/mesh.wgsl), one per
 * set of defines the MeshShaders of the scenes need (box_shader_variant). The application
 * shaders have the handles below it. */
#define BOX_RENDER_SHADER_VARIANT_FIRST (1024)

/** First shader handle of the variants of the terrain shader (etc/shaders/terrain.wgsl), one
 * per set of defines the scenes with a Terrain need */
#define BOX_RENDER_SHADER_TERRAIN_FIRST (1792)

/** One past the last shader handle of a variant */
#define BOX_RENDER_SHADER_VARIANT_END (2048)

/** Check whether a shader handle is a variant of the terrain shader.
 *
 * @param pipeline The shader handle of a batch
 * @return Whether the batch draws the tiles of a Terrain
 */
static inline bool box_render_is_terrain(
    uint32_t pipeline)
{
    return pipeline >= BOX_RENDER_SHADER_TERRAIN_FIRST &&
        pipeline < BOX_RENDER_SHADER_VARIANT_END;
}

/** Check whether a shader handle is a variant of the mesh shader or of the terrain shader.
 *
 * @param pipeline The shader handle of a batch
 * @return Whether the batch draws 3D shapes
 */
static inline bool box_render_is_mesh(
    uint32_t pipeline)
{
    return pipeline >= BOX_RENDER_SHADER_VARIANT_FIRST &&
        pipeline < BOX_RENDER_SHADER_VARIANT_END;
}

/** Buffer handle of the change buffer the scatter pass reads changed instances from */
#define BOX_RENDER_BUFFER_CHANGES (1)

/** Buffer handle of the clip buffer: the areas of the ClipChildren elements the 2D draws read,
 * box_render_clip_t by clip index */
#define BOX_RENDER_BUFFER_CLIPS (2)

/** Buffer handle of the mover table: the world transform of each mover,
 * box_render_transform_t by mover index, index 0 the identity. The compose pass places the
 * instances of the mover pages with it. */
#define BOX_RENDER_BUFFER_MOVERS (4)

/** Most nested clips a 2D draw intersects; clips further up the hierarchy are not applied */
#define BOX_RENDER_CLIP_DEPTH (16)

/** Buffer handle of the first instance page, the first handle of the instance pages.
 *
 * Every batch draws a run of slots of one instance page: a storage buffer per stream of at most its
 * store's chunk (box_draws_layout_chunk). Only frame pages have the frame stream and plain mesh and
 * 2D pages no surface stream (BOX_RENDER_INSTANCE_STREAMS_PLAIN); zero records bind instead.
 *
 * box_render_batch_t.instances is the transform stream of the page, first_instance its slot.
 * Page p has the handle BOX_RENDER_BUFFER_FIRST + p * BOX_RENDER_INSTANCE_STREAMS + s for stream
 * s; a released page index is reused by the next page the store needs. */
#define BOX_RENDER_BUFFER_FIRST (16)

/** Buffers of a mesh instance page of the MappingFrame materials under a mover, one per stream,
 * at consecutive handles; the handles of every page leave room for this many */
#define BOX_RENDER_INSTANCE_STREAMS (5)

/** Pages each kind of instance page has handles for */
#define BOX_RENDER_PAGE_RANGE (0x00400000u)

/** Buffers of a mesh instance page with parametric surfaces: transform, shading and surface */
#define BOX_RENDER_INSTANCE_STREAMS_SURFACE (3)

/** Buffers of a plain mesh or a 2D instance page: the transform and the shading stream */
#define BOX_RENDER_INSTANCE_STREAMS_PLAIN (2)

/** Buffers of a 2D instance page: the transform and the shading stream */
#define BOX_RENDER_INSTANCE_STREAMS_2D (BOX_RENDER_INSTANCE_STREAMS_PLAIN)

/** Buffer handle of the first instance page of the meshes with a parametric surface, which have
 * the surface stream. Page p of these pages has the handle
 * BOX_RENDER_BUFFER_FIRST_SURFACE + p * BOX_RENDER_INSTANCE_STREAMS + s for stream s. */
#define BOX_RENDER_BUFFER_FIRST_SURFACE \
    (BOX_RENDER_BUFFER_FIRST + BOX_RENDER_INSTANCE_STREAMS * BOX_RENDER_PAGE_RANGE * 1u)

/** Buffer handle of the first instance page of the plain meshes whose material uses
 * MappingFrame, which have the frame stream but no surface stream. Page p of these pages has the
 * handle BOX_RENDER_BUFFER_FIRST_FRAME + p * BOX_RENDER_INSTANCE_STREAMS + s for stream s. */
#define BOX_RENDER_BUFFER_FIRST_FRAME \
    (BOX_RENDER_BUFFER_FIRST + BOX_RENDER_INSTANCE_STREAMS * BOX_RENDER_PAGE_RANGE * 2u)

/** Buffer handle of the first instance page of the meshes with a parametric surface whose
 * material uses MappingFrame, which have every stream. Page p of these pages has the handle
 * BOX_RENDER_BUFFER_FIRST_FRAME_SURFACE + p * BOX_RENDER_INSTANCE_STREAMS + s for stream s. */
#define BOX_RENDER_BUFFER_FIRST_FRAME_SURFACE \
    (BOX_RENDER_BUFFER_FIRST + BOX_RENDER_INSTANCE_STREAMS * BOX_RENDER_PAGE_RANGE * 3u)

/** Buffer handle of the first instance page of the 2D shapes and glyphs. Page p of the 2D pages
 * has the handle BOX_RENDER_BUFFER_FIRST_2D + p * BOX_RENDER_INSTANCE_STREAMS + s for stream s. */
#define BOX_RENDER_BUFFER_FIRST_2D \
    (BOX_RENDER_BUFFER_FIRST + BOX_RENDER_INSTANCE_STREAMS * BOX_RENDER_PAGE_RANGE * 4u)

/** Buffer handle of the first mover page: the plain mesh pages of the shapes that move with a
 * mover, an ancestor that owns DynamicTransform.
 *
 * Their transform stream holds the transforms relative to the mover and their mover stream the
 * index of the mover; the compose pass writes their world transforms into a buffer the passes
 * bind in place of the transform stream.
 *
 * The mover pages with a surface, a frame or both follow at BOX_RENDER_PAGE_RANGE pages each. */
#define BOX_RENDER_BUFFER_FIRST_MOVER \
    (BOX_RENDER_BUFFER_FIRST + BOX_RENDER_INSTANCE_STREAMS * BOX_RENDER_PAGE_RANGE * 5u)

/** Buffer handle of the first mover page with a parametric surface */
#define BOX_RENDER_BUFFER_FIRST_MOVER_SURFACE \
    (BOX_RENDER_BUFFER_FIRST + BOX_RENDER_INSTANCE_STREAMS * BOX_RENDER_PAGE_RANGE * 6u)

/** Buffer handle of the first mover page of the MappingFrame materials */
#define BOX_RENDER_BUFFER_FIRST_MOVER_FRAME \
    (BOX_RENDER_BUFFER_FIRST + BOX_RENDER_INSTANCE_STREAMS * BOX_RENDER_PAGE_RANGE * 7u)

/** Buffer handle of the first mover page with a parametric surface of the MappingFrame
 * materials */
#define BOX_RENDER_BUFFER_FIRST_MOVER_FRAME_SURFACE \
    (BOX_RENDER_BUFFER_FIRST + BOX_RENDER_INSTANCE_STREAMS * BOX_RENDER_PAGE_RANGE * 8u)

/** Handle past the handles of the instance pages */
#define BOX_RENDER_BUFFER_PAGES_END \
    (BOX_RENDER_BUFFER_FIRST + BOX_RENDER_INSTANCE_STREAMS * BOX_RENDER_PAGE_RANGE * 9u)

/** Stream of the transforms of an instance page, box_render_transform_t per slot */
#define BOX_RENDER_STREAM_TRANSFORM (0)

/** Stream of the surface parameters of a mesh instance page with parametric surfaces,
 * box_render_surface_t per slot; plain mesh pages and 2D pages have none */
#define BOX_RENDER_STREAM_SURFACE (2)

/** Stream of the transforms relative to the texture frame of a frame page, the pages of the
 * MappingFrame materials and of the MappingObject materials under a TextureFrame:
 * box_render_transform_t per slot. Every other page has none.
 *
 * For MappingFrame the inverse of the world transform of the nearest TextureFrame, its scale
 * included, times the model matrix (the model matrix without a frame); for MappingObject the model
 * matrix with its axes divided by the uniform world scale of the frame. */
#define BOX_RENDER_STREAM_FRAME (3)

/** Stream of the movers of a mover page, uint32_t per slot: the index of the mover in the mover
 * table in the bits of BOX_RENDER_MOVER_INDEX, and BOX_RENDER_MOVER_FRAME when the compose pass
 * places the frame record with the mover too. Every other page has none */
#define BOX_RENDER_STREAM_MOVER (4)

/** Bits of the mover index of a record of the mover stream */
#define BOX_RENDER_MOVER_INDEX (0x7FFFFFFFu)

/** Bit of a record of the mover stream whose frame record is relative to the mover */
#define BOX_RENDER_MOVER_FRAME (0x80000000u)

/** Kinds of instance pages, by the range of their handles */
typedef enum box_render_page_kind_t {
    BOX_RENDER_PAGE_SURFACE = 1 << 0,   /**< The page has the surface stream */
    BOX_RENDER_PAGE_FRAME = 1 << 1,     /**< The page has the frame stream */
    BOX_RENDER_PAGE_MOVER = 1 << 2,     /**< The page has the mover stream */
    BOX_RENDER_PAGE_2D = 1 << 3         /**< A page of 2D shapes and glyphs */
} box_render_page_kind_t;

/** Get the kind of the instance page of a buffer handle.
 *
 * @param handle Handle of a stream of the page
 * @return box_render_page_kind_t flags, 0 for a plain mesh page or a handle of no page
 */
static inline uint32_t box_render_page_kind(
    uint32_t handle)
{
    static const uint32_t kinds[9] = {
        0, BOX_RENDER_PAGE_SURFACE, BOX_RENDER_PAGE_FRAME,
        BOX_RENDER_PAGE_FRAME | BOX_RENDER_PAGE_SURFACE, BOX_RENDER_PAGE_2D,
        BOX_RENDER_PAGE_MOVER, BOX_RENDER_PAGE_MOVER | BOX_RENDER_PAGE_SURFACE,
        BOX_RENDER_PAGE_MOVER | BOX_RENDER_PAGE_FRAME,
        BOX_RENDER_PAGE_MOVER | BOX_RENDER_PAGE_FRAME | BOX_RENDER_PAGE_SURFACE
    };
    uint32_t result = 0;
    if (handle >= BOX_RENDER_BUFFER_FIRST && handle < BOX_RENDER_BUFFER_PAGES_END) {
        result = kinds[(handle - BOX_RENDER_BUFFER_FIRST) /
            (BOX_RENDER_INSTANCE_STREAMS * BOX_RENDER_PAGE_RANGE)];
    }

    return result;
}

/** Byte alignment of a scatter segment in the change buffer, the storage offset alignment */
#define BOX_RENDER_SCATTER_ALIGN (256)

/** Words of the header of a scatter segment: count, words per instance and two unused */
#define BOX_RENDER_SCATTER_HEADER (4)

/** First target handle of captures, the handles below belong to surfaces */
#define BOX_RENDER_CAPTURE_TARGET_FIRST (0x40000000u)

/** First shader handle of application shaders, the handles below are engine shaders */
#define BOX_RENDER_SHADER_FIRST (64)

/** Texture layers of a batch: albedo, emissive, ORM and normal, as in PbrTextures */
#define BOX_RENDER_TEXTURE_SLOTS (4)

/** Layers of a TextureLayers */
#define BOX_RENDER_LAYERS (4)

#define BOX_RENDER_LAYER_HAS_ORM (2u)
#define BOX_RENDER_LAYER_HAS_NORMAL (4u)
#define BOX_RENDER_LAYER_HAS_MASK (8u)
#define BOX_RENDER_LAYER_UV (16u)
#define BOX_RENDER_LAYER_REPEAT (32u)
#define BOX_RENDER_LAYER_GROUND (64u)
#define BOX_RENDER_LAYER_WINDOW (128u)

/** Anisotropic samples of the texture samplers when no surface sets them */
#define BOX_RENDER_ANISOTROPY_DEFAULT (4)

/** Bytes of texture images a packet carries before the rest waits for the next frame */
#define BOX_RENDER_TEXTURE_BUDGET (32 * 1024 * 1024)

/** Flag of a texture handle that samples the image of the target in its low bits */
#define BOX_RENDER_TEXTURE_TARGET (0x80000000u)

/** Bytes of packet data a reused packet always keeps; a larger block shrinks to the largest frame
 * of BOX_RENDER_DATA_TRIM_RESETS resets in a row that fit in this size or used under a
 * BOX_RENDER_DATA_TRIM_FILL share of it */
#define BOX_RENDER_DATA_KEEP (16 * 1024 * 1024)

/** Divisor of the capacity of a large data block under which a frame counts as using little */
#define BOX_RENDER_DATA_TRIM_FILL (4)

/** Resets in a row that use little of a large data block before the block is freed */
#define BOX_RENDER_DATA_TRIM_RESETS (120)

/** Phase after EcsOnStore in which modules append what a frame renders to its packet */
extern ECS_DECLARE(RenderExtract);

/** Phase after RenderExtract that decides which targets that redraw on change draw their views
 * in the frame (redraw.c) */
extern ECS_DECLARE(RenderRedraw);

/** Phase after RenderRedraw that hands the packet of the frame to the renderer */
extern ECS_DECLARE(RenderSubmit);

/** Kind of backend object a resource change applies to */
typedef enum box_render_resource_kind_t {
    BOX_RENDER_BUFFER,   /**< GPU buffer, the target of uploads */
    BOX_RENDER_MESH,     /**< Vertex and index data */
    BOX_RENDER_MESH_EDGES, /**< Edge adjacency of the wire draws of the mesh of its handle,
                           *   box_render_mesh_edges_t */
    BOX_RENDER_TEXTURE,  /**< Sampled texture */
    BOX_RENDER_TARGET,   /**< Surface or offscreen target that views render into */
    BOX_RENDER_SHADER,   /**< Shader module or pipeline */
    BOX_RENDER_VOLUME,   /**< Irradiance probe volume of a scene with LightBake */
    BOX_RENDER_REFLECTION, /**< Cubemap array of the reflection probes of a scene */
    BOX_RENDER_ATMOSPHERE, /**< Transmittance and multi scattering LUTs of a scene */
    BOX_RENDER_ENVIRONMENT, /**< Cubemap of an environment source */
    BOX_RENDER_ENVIRONMENT_IMAGE, /**< Equirectangular image an EnvironmentImage writes into the
                                  *   cubemap of its handle */
    BOX_RENDER_ATMOSPHERE_ENVIRONMENT, /**< Sky an Atmosphere renders into the cubemap of its
                                       *   handle */
    BOX_RENDER_SHADOW_ATLAS, /**< Depth32Float shadow atlas of the spot and point light tiles
                             *   of a scene */
    BOX_RENDER_TEXTURE_GRAPH, /**< Compiled TextureGraph the backend evaluates into the image
                             *   of the texture of its handle, box_render_texture_graph_t */
    BOX_RENDER_TEXTURE_NODE_KIND, /**< Node kind of the texture graphs whose id is its handle,
                             *   box_render_texture_node_kind_t */
    BOX_RENDER_BINDING      /**< Textures, sampler, TextureBlend and TextureLayers the
                             *   batches with its handle bind, box_render_binding_t */
} box_render_resource_kind_t;

/** What a resource change does to its object */
typedef enum box_render_resource_op_t {
    BOX_RENDER_CREATE,   /**< Create the object, or recreate it when the handle exists */
    BOX_RENDER_UPDATE,   /**< Change the object in place */
    BOX_RENDER_PREPARE,         /**< Prepare a resource for use */
    BOX_RENDER_DESTROY   /**< Release the object and its handle */
} box_render_resource_op_t;

/** Creation, change or release of a backend object, applied before the views render */
typedef struct box_render_resource_t {
    box_render_resource_kind_t kind; /**< Kind of object */
    box_render_resource_op_t op;     /**< What happens to it */
    uint32_t handle;                 /**< Handle the main thread assigned to the object */
    uint32_t size;                   /**< Bytes of the description, 0 for none */
    uint32_t data;                   /**< Offset of the description in the packet data */
} box_render_resource_t;

/** Bytes written into a buffer before the views render */
typedef struct box_render_upload_t {
    uint32_t buffer;    /**< Handle of the destination buffer */
    uint32_t offset;    /**< Byte offset in the destination buffer */
    uint32_t size;      /**< Bytes to write */
    uint32_t data;      /**< Offset of the bytes in the packet data */
} box_render_upload_t;

/** Projection of a cookie that casts the shadows of a CloudLayer: Plane, read as its clouds */
#define BOX_RENDER_COOKIE_CLOUDS (2)

/** The LightCookie of the first directional light of a view, resolved for the backend */
typedef struct box_render_view_cookie_t {
    uint32_t texture;        /**< Backend handle of its texture, 0 for no cookie: no texture, a
                              *   texture the backend has no image of yet, no effect */
    uint32_t projection;     /**< LightCookieProjection, or BOX_RENDER_COOKIE_CLOUDS */
    float inv_size;          /**< One over the world units the texture repeats over */
    float height;            /**< World Y of the plane of the Plane projection */
    float offset[2];         /**< Offset plus velocity times the total time in world units,
                              *   wrapped to [0, size) */
    float threshold;         /**< Value at which the remapped cookie is half lit */
    float softness;          /**< Half the range of values the remap ramps over */
    float strength;          /**< Mix from no cookie to the remapped value */
    float density;           /**< Density of the CloudLayer of BOX_RENDER_COOKIE_CLOUDS */
    float axis_x[3];         /**< Local X axis of the light in world space, normalized */
    float axis_y[3];         /**< Local Y axis of the light in world space, normalized */
    uint32_t tile[2];        /**< Tile of the texture coordinate of the floating origin among
                              *   the BOX_RENDER_CLOUD_WEATHER_TILES of the weather of clouds */
} box_render_view_cookie_t;

/** The lights a view is shaded with: the light buffer of its scene and its ambient light */
typedef struct box_render_view_lights_t {
    bool enabled;            /**< Shade with the lights, else draw base color and emission */
    bool apart;              /**< The suns are those of the apart sector of the eye, not those of
                              *   the scene */
    uint32_t buffer;         /**< Handle of the light buffer, BOX_RENDER_BUFFER_LIGHT_FIRST for
                              *   the shared buffer of the default sun */
    uint32_t directional;    /**< Directional lights at the start of the buffer */
    uint32_t count;          /**< Lights in the buffer, the directional ones included */
    float ambient_sky[4];    /**< Linear ambient light from above */
    float ambient_ground[4]; /**< Linear ambient light from below */
    float sun[3];            /**< Direction toward the first directional light, if any */
    float sun_color[3];      /**< Linear color times intensity of that light */
    box_render_view_cookie_t cookie; /**< LightCookie of that light, texture 0 for none */
} box_render_view_lights_t;

/** The shadow settings of a view, resolved, with the view depths its cascades end at.
 *
 * The first directional light of the scene casts the cascades; they are fitted to the target
 * the view renders into, because the frustum follows its aspect. The spot lights with a tile in
 * the shadow atlas of the scene are shadowed through it.
 */
typedef struct box_render_view_shadows_t {
    bool enabled;           /**< The view renders shadows and its scene has a directional light */
    bool apart;             /**< That light is the own sun of the apart sector of the eye, whose
                             *   casters alone the cascades render: nothing of the outdoors */
    int32_t cascades;       /**< Cascades, 1 to BOX_RENDER_SHADOW_CASCADES */
    int32_t resolution;     /**< Edge of a cascade in texels */
    int32_t filter_size;    /**< Width of the tent filter in texels, odd, 1 to
                             *   BOX_RENDER_SHADOW_FILTER_MAX */
    float depth_bias;       /**< Depth offset of the comparison in texels */
    float normal_offset;    /**< Offset of the lookup along the geometric normal in texels at
                             *   grazing light, scaled by 1 - N.L */
    float fade;             /**< Fraction of the last cascade that fades out */
    float blend;            /**< Fraction of the half extent of a cascade that blends into
                             *   the next one at its edge */
    float min_texels;       /**< Projected size in texels of a cascade below which a caster
                             *   is not drawn into it, 0 for none */
    float near_;            /**< View depth the first cascade starts at */
    float splits[BOX_RENDER_SHADOW_CASCADES]; /**< View depth each cascade ends at */
    float direction[3];     /**< Direction toward the light that casts the shadows */
    int32_t refresh_budget; /**< Cascades a frame renders again whole at most while the light
                             *   direction changes, 0 for every cascade */
    bool spots;             /**< The view samples the spot and point light tiles of the atlas
                             *   of its scene: it renders shadows and is lit; filter_size,
                             *   depth_bias and normal_offset apply, in texels of a tile */
    uint32_t atlas;         /**< Handle of that atlas and its tile buffer, 0 for none */
    uint32_t tiles;         /**< Tile records of that atlas */
} box_render_view_shadows_t;

/** Tiles of a cloud texture along each axis that the weather of the clouds repeats over */
#define BOX_RENDER_CLOUD_WEATHER_TILES (32)

/** A CloudLayer of the scene of a view, resolved for the sky pass of the view */
typedef struct box_render_cloud_layer_t {
    uint32_t texture;       /**< Backend handle of its texture */
    float inv_size;         /**< One over the world units the texture repeats over */
    float height;           /**< World Y of the layer minus that of the camera */
    float altitude;         /**< World Y of the layer */
    float offset[2];        /**< Offset plus velocity times the total time in world units,
                             *   wrapped to [0, size) */
    float origin[2];        /**< Texture coordinate of the camera: its world X and Z plus the
                             *   offset over the size, wrapped to [0, 1) in double precision */
    uint32_t tile[2];       /**< Tile of the texture coordinate of the camera among the
                             *   BOX_RENDER_CLOUD_WEATHER_TILES of its weather */
    float threshold;        /**< Value at which the thickness is one half */
    float softness;         /**< Half the range of values the thickness ramps from 0 to 1 over */
    float density;          /**< Scale of the optical depth of the clouds */
    float tint[3];          /**< Linear tint */
    ecs_entity_t entity;    /**< Entity with the CloudLayer */
} box_render_cloud_layer_t;

/** What the sky view and aerial perspective passes of a view read besides the medium of the
 * atmosphere of its scene */
typedef struct box_render_view_atmos_t {
    float sun[4];           /**< Direction toward the sun, w unused; (0, -1, 0) without one */
    float sun_color[4];     /**< Top of atmosphere irradiance of the sun: its light color times
                             *   intensity before the transmittance, 0 without one */
    float night[4];         /**< Linear night_tint times night_intensity */
    float sun_disk[4];      /**< Cosine and sine of the angular radius of the sun disk and its
                             *   sun_disk_intensity, w unused */
    float moon[4];          /**< Direction toward the moon and in w its moon_illumination;
                             *   (0, -1, 0, 0) without one */
    float moon_color[4];    /**< Top of atmosphere irradiance of the moon: its light color times
                             *   intensity before the transmittance, 0 without one */
    float moon_disk[4];     /**< Cosine and sine of the angular radius of the moon disk, its
                             *   moon_disk_intensity times moon_albedo and its earthshine */
    float altitude;         /**< Altitude of the camera above the ground in km, at least 1 m */
    float mie_anisotropy;   /**< Mie phase asymmetry g */
    float aerial_distance;  /**< Far end of the aerial perspective volume in km */
    float aerial_intensity; /**< Scale of the scattering and extinction of the volume */
    float km_per_unit;      /**< Kilometers in a world unit, the inverse of units_per_km */
    float fog_light[4];     /**< Direction toward the main light of the atmosphere, the sun or
                             *   the moon, and in w the fade of its disk at the horizon; w 0
                             *   without one */
    float fog_moon[4];      /**< Radiance the fog scatters toward the moon as the main light,
                             *   its attenuated color over pi, a glow the sky view hardly
                             *   holds; w 1 when the moon is the main light */
    bool sky;               /**< LightSettings.atmosphere: the view draws the sky and applies
                             *   the aerial perspective to its 3D meshes */
    ecs_entity_t entity;    /**< Entity with the Atmosphere of the scene of the view */
    box_render_cloud_layer_t clouds[BOX_CLOUD_LAYER_MAX]; /**< The cloud layers with a loaded
                             *   texture by ascending altitude, for views with sky */
    int32_t cloud_count;    /**< Layers in clouds */
} box_render_view_atmos_t;

/** The environment a view is lit with, resolved from LightSettings.environment */
typedef struct box_render_view_env_t {
    uint32_t handle;        /**< Handle of the BOX_RENDER_ENVIRONMENT, 0 for none */
    float intensity;        /**< Scale of the environment light */
    float yaw;              /**< Rotation of the environment about +Y in radians */
    bool background;        /**< Draw the environment in place of the clear color */
} box_render_view_env_t;

/** A box of a tree of the spatial index the debug pass of a view draws (BvhDebug), matching
 * BvhBox in debug_bvh.wgsl */
typedef struct box_render_debug_box_t {
    vec3 min;           /**< Minimum corner in the sector of its pose */
    uint32_t kind;      /**< BOX_SPATIAL_STATIC, BOX_SPATIAL_DYNAMIC, BOX_SPATIAL_UI or
                         *   BOX_RENDER_DEBUG_BOX_MOVER, with BOX_RENDER_DEBUG_BOX_LEAF for the
                         *   leaf of an entity */
    vec3 max;           /**< Maximum corner in the sector of its pose */
    uint32_t depth;     /**< Depth of the box in its tree, 0 for the root */
    uint32_t pose;      /**< Index of the matrix that places the box in the debug poses of the
                         *   view, 0 for the identity of the boxes in world space */
    uint32_t style;     /**< BOX_RENDER_DEBUG_STYLE_* color of the lines of a portal world box,
                         *   0 for the color of its tree */
    uint32_t padding[2]; /**< Pads the box to the 48 bytes of BvhBox */
} box_render_debug_box_t;

/** Styles of box_render_debug_box_t.style, the colors of debug_bvh.wgsl */
#define BOX_RENDER_DEBUG_STYLE_TREE (0u)           /**< The color of the tree of the box */
#define BOX_RENDER_DEBUG_STYLE_SECTOR_HERE (1u)    /**< Sector of the camera */
#define BOX_RENDER_DEBUG_STYLE_SECTOR_SEEN (2u)    /**< Sector the camera sees */
#define BOX_RENDER_DEBUG_STYLE_PORTAL_PASSED (3u)  /**< Portal looked through */
#define BOX_RENDER_DEBUG_STYLE_PORTAL_SKY (4u)     /**< Portal that only lets the sky through */
#define BOX_RENDER_DEBUG_STYLE_PORTAL_LEFT_OUT (5u) /**< Portal not looked through */
#define BOX_RENDER_DEBUG_STYLE_PORTAL_SHUT (6u)    /**< Portal that is shut */
#define BOX_RENDER_DEBUG_STYLE_CLIPPED (7u)        /**< Part of a portal a frustum leaves */
#define BOX_RENDER_DEBUG_STYLE_OCCLUDER (8u)       /**< Occluder */
#define BOX_RENDER_DEBUG_STYLE_FROZEN (9u)         /**< Frustum and portal cones of a frozen
                                                    *   traversal */
#define BOX_RENDER_DEBUG_STYLE_SECTOR_UNSEEN (10u) /**< Sector a frozen traversal did not reach */

/** Tree of box_render_debug_box_t.kind of the tree of a mover in its frame */
#define BOX_RENDER_DEBUG_BOX_MOVER (3u)

/** Bit of box_render_debug_box_t.kind of the leaf of an entity */
#define BOX_RENDER_DEBUG_BOX_LEAF (4u)

/** Mesh shaders of a scene a view names, a scene with more requests the pipelines of the
 * others when a shape first draws with them */
#define BOX_RENDER_MESH_SHADERS_MAX (32)

/** A mesh shader of the scene of a view (MeshShader, render/variants.h) */
typedef struct box_render_mesh_shader_t {
    uint32_t shader;        /**< Shader handle of its module */
    uint32_t depth;         /**< Shader handle of the module of its depth prepass */
    uint32_t features;      /**< BOX_RENDER_FEATURE_MATERIALS features of the MeshShader */
    uint32_t blend;         /**< BlendMode of its shapes */
} box_render_mesh_shader_t;

/** The sectors a mirror, a reflection probe or a light bake shows (box_portal_place) */
typedef struct box_render_place_t {
    uint32_t key;           /**< 0 for every sector, else a hash of those it does not show */
    int32_t first;          /**< First of its flags in the sunlit flags of the packet, one per
                             *   sector of the portal index, true for those it shows */
    int32_t count;          /**< Sectors it flags, 0 for every sector */
} box_render_place_t;

/** A PlanarReflection a view renders a mirrored image of, resolved by the extract
 * (planar_reflections.c). The planes and matrices are in world space. */
typedef struct box_render_planar_t {
    ecs_entity_t entity;    /**< Entity with the PlanarReflection */
    int32_t slot;           /**< Slot of the reflection in its view, 0 for the plane nearest to
                             *   the camera, below BOX_PLANAR_REFLECTION_MAX */
    float plane[4];         /**< Unit normal, the local +Y of the entity, and minus its dot with
                             *   the position: positive on the front side */
    float clip[4];          /**< The plane moved by PlanarReflection.clip_offset against its
                             *   normal, which keeps what is on its positive side */
    mat4 reflection;        /**< Mirrors a point about the plane */
    mat4 view_matrix;       /**< View matrix of the mirrored camera: the view matrix of the view
                             *   times the reflection */
    float camera[3];        /**< World position of the mirrored camera */
    float resolution;       /**< PlanarReflection.resolution, 0.125 to 1 */
    uint32_t exclude_page;  /**< Handle of the transform stream of the instance page of the shape
                             *   of the entity, which the reflection does not draw, 0 for none */
    uint32_t exclude_slot;  /**< Slot of that shape in the page */
    vec4 owner[3];          /**< Rows of the transform of that instance as its page holds it,
                             *   which its vertices compare to find their reflection slot */
    float distortion;       /**< PlanarReflection.distortion */
    box_render_place_t place; /**< The sectors it shows, those of the sector of the entity */
} box_render_planar_t;

/** The culling of a view, resolved from its CullSettings */
typedef struct box_render_view_cull_t {
    bool enabled;           /**< Instances outside the frustum or too small are not drawn */
    bool occlusion;         /**< Instances hidden behind what the view drew are not drawn,
                             *   false for a view with WireframeOnly, which writes no depth */
    float min_dimension;    /**< Projected size in pixels below which an instance is culled */
    bool bounds;            /**< Batches outside a frustum of the view, by their world bounds,
                             *   are not drawn in it; only with enabled */
    bool receivers;         /**< The cascades leave out the dynamic casters whose shadow falls
                             *   on no surface the view draws; only with enabled */
} box_render_view_cull_t;

/** The ambient occlusion of a view, resolved from the first enabled Gtao of its effects */
typedef struct box_render_view_gtao_t {
    bool enabled;           /**< The view is lit, has a perspective camera and lists a Gtao */
    ecs_entity_t effect;    /**< The Gtao entity, keys the images the passes keep */
    Gtao settings;          /**< Resolved settings */
} box_render_view_gtao_t;

/** The height fog of a view, resolved from the first enabled HeightFog of its effects */
typedef struct box_render_view_height_fog_t {
    bool enabled;           /**< The view lists a HeightFog */
    bool water;             /**< It is the body of the Water the near plane reaches under, or that
                             *   a view in a sector looks out into (water_below.c), of one
                             *   density up to the base height */
    bool window;            /**< The eye is not in that Water, it looks out into it from a
                             *   sector */
    uint32_t owner;         /**< Owner code of that Water (box_sector_owner_code) */
    bool lit;               /**< That Water is in a room, which light lights */
    float light[3];         /**< Diffuse light of the room on the surface (box_render_lights_up) */
    float time;             /**< Render time in seconds the waves of its water line move with,
                             *   wrapped to the minute they repeat in */
    float caustics[6];      /**< WaterCaustics of that Water: the offset of its water frame, 1 over
                             *   its scale, its phase, strength and depth, as in
                             *   box_render_material_t; a strength of 0 for none */
    HeightFog settings;     /**< Resolved settings, the base height relative to the origin */
} box_render_view_height_fog_t;

#define BOX_RENDER_FEATURE_REFLECTIONS (1u << 1)
#define BOX_RENDER_FEATURE_PUNCTUAL_SHADOWS (1u << 2)
#define BOX_RENDER_FEATURE_COOKIES (1u << 3)
#define BOX_RENDER_FEATURE_ENVIRONMENT (1u << 4)
#define BOX_RENDER_FEATURE_AERIAL (1u << 5)
#define BOX_RENDER_FEATURE_SHEEN (1u << 6)
#define BOX_RENDER_FEATURE_CLEAR_COAT (1u << 7)
#define BOX_RENDER_FEATURE_ANISOTROPY (1u << 8)
#define BOX_RENDER_FEATURE_DIFFUSE_TRANSMISSION (1u << 9)
#define BOX_RENDER_FEATURE_TRIPLANAR (1u << 10)
#define BOX_RENDER_FEATURE_FRESNEL (1u << 11)
#define BOX_RENDER_FEATURE_TRANSMISSION (1u << 12)

#define BOX_RENDER_FEATURE_ALPHA_CUTOUT (1u << 14)
#define BOX_RENDER_FEATURE_BLEND_MODES (1u << 15)

/** Planes of the frustum a view culls with, box_render_view_frustum */
typedef struct box_render_frustum_t {
    vec4 planes[6];         /**< Normals of unit length facing inward */
    int32_t count;          /**< Planes in planes, only the near and far ones for an
                             *   orthographic camera sized by its surface */
} box_render_frustum_t;

/** The frozen camera of a view (ViewFreeze), which culls in place of the camera that draws */
typedef struct box_render_view_freeze_t {
    bool enabled;           /**< The view is frozen, else the other members are zero */
    int64_t frame;          /**< Frame of the packet that captured it */
    mat4 camera_transform;  /**< World transform of the frozen camera */
    mat4 view_matrix;       /**< Inverse of the camera transform */
    Camera camera_data;     /**< Settings of the frozen camera */
} box_render_view_freeze_t;

/** An instance a view outlines (box_render_view_outline_t), in the data of the packet */
typedef struct box_render_outline_t {
    int32_t batch;              /**< Index of a batch of the packet with the instance page and
                                 *   the pipelines of the instance */
    uint32_t slot;              /**< Slot of the instance in its instance page */
    uint32_t level;             /**< Level of detail the view draws the instance at */
    uint32_t active;            /**< 1 when the instance is under ViewOutline.active, else 0 */
} box_render_outline_t;

/** The outline of a view (ViewOutline): the instances it outlines, ordered by batch, level and
 * active, and its look */
typedef struct box_render_view_outline_t {
    rgba color;                 /**< Color of the line */
    rgba active_color;          /**< Color of the line around the active instances */
    float width;                /**< Width of the line in points */
    float hidden;               /**< Opacity of the line where geometry is in front */
    uint32_t data;              /**< Offset of the box_render_outline_t in the packet data */
    int32_t count;              /**< Instances, 0 for no outline */
} box_render_view_outline_t;

/** A view of the frame: the camera it renders, the scene it draws and how it clears.
 *
 * The projection is built by the renderer per target, because its aspect follows the
 * surface; views are in render order: by View.order, then in the order they were created.
 */
typedef struct box_render_view_t {
    ecs_entity_t view;          /**< Entity with the View component */
    uint64_t key;               /**< What the backend keeps the state of the view by: view, for a
                                 *   view through a warp a hash of the views and warps it is
                                 *   seen through */
    int32_t outer;              /**< Index plus one of the view it is drawn in, whose eye sees
                                 *   it through a warp, 0 for a view of its own. It comes after
                                 *   that view, has its View and target, draws into its image,
                                 *   depth and stencil, and has no effect passes */
    int32_t warp;               /**< Portal of that warp in the portal index */
    int32_t order;              /**< View.order, the views render in ascending order */
    ecs_entity_t camera;        /**< Entity with the Camera component */
    ecs_entity_t parent;        /**< Parent of the view, matched against Surface.view_root */
    ecs_entity_t scene;         /**< Scene root of the camera, 0 for the default scene */
    ecs_entity_t place;         /**< Apart sector the eye is in, whose own sun and sky stand in
                                 *   for those of the scene (box_sector_place), else the scene */
    mat4 camera_transform;      /**< World transform of the camera */
    mat4 view_matrix;           /**< Inverse of the camera transform */
    Camera camera_data;         /**< Settings of the camera */
    box_render_view_freeze_t freeze; /**< Frozen camera of the view, read what culls through
                                 *   box_render_view_cull_camera and its siblings */
    box_render_frustum_t frustum; /**< Frustum of the camera it culls with, which the extracts
                                 *   test shapes against (box_render_view_sees) */
    ClearSettings clear;        /**< Clear settings of the view */
    LightSettings light_settings; /**< View.lighting with its scene resolved to the scene whose
                                 *   lights light the view; all zero but the scene, which is
                                 *   the scene of the view, without a View */
    ShadowSettings shadow_settings; /**< View.shadows, all zero without a View */
    uint32_t target;            /**< Handle of the only target that renders the view, 0 for any */
    bool claimed;               /**< A surface has the parent of the view as its view_root, so
                                 *   surfaces without a view_root skip the view */
    box_render_view_lights_t lights; /**< Lights of the scene, filled by the light extract */
    box_render_view_shadows_t shadows; /**< Shadows of the view, filled by the shadow extract */
    box_render_view_cull_t cull; /**< Culling of the view and of its shadow casters */
    int32_t effect_first;       /**< Index of the first effect pass of the view in the packet */
    int32_t effect_count;       /**< Effect passes of the view, 0 renders without an HDR target */
    box_render_view_gtao_t gtao; /**< Ambient occlusion of the indirect light, which runs between
                                 *   the depth prepass and the forward pass, not in the chain */
    box_render_view_height_fog_t height_fog; /**< Height fog the forward pass applies, not in
                                 *   the chain */
    uint32_t volume;            /**< Probe volume the view samples, 0 for the hemisphere ambient */
    uint32_t volume_buffer;     /**< Probe buffer of the volume the view samples, 0 or 1 */
    uint32_t sector_volume;     /**< Sector grid the view samples in its sector and through the
                                 *   portals of that sector, 0 for none (bake_sector.c) */
    uint32_t sector_volume_buffer; /**< Probe buffer of that grid, 0 or 1 */
    uint32_t reflections;       /**< Reflection probe buffer of the scene, 0 for none or when
                                 *   the view does not sample reflection probes */
    uint32_t reflection_count;  /**< Resident reflection probes in that buffer */
    uint32_t reflection_listed; /**< Probes of that buffer the clusters list: the resident
                                 *   ReflectionProbes, which come before the scene probe */
    uint32_t atmosphere;        /**< Handle of the BOX_RENDER_ATMOSPHERE of its scene, 0 when the
                                 *   scene has no valid Atmosphere and the view runs no
                                 *   atmosphere pass */
    box_render_view_atmos_t atmos; /**< Inputs of its sky view and aerial perspective */
    box_render_view_env_t environment; /**< Environment the view is lit with */
    int32_t planet_first;       /**< Index of the first planet atmosphere of the view in the
                                 *   packet */
    int32_t planet_count;       /**< Planet atmospheres the view draws, back to front, filled
                                 *   by the atmosphere extract for a lit view with a depth */
    int32_t star_first;         /**< Index of the first star field of the view in the packet */
    int32_t star_count;         /**< Star fields the view draws, filled by the star field
                                 *   extract for a lit view with a perspective camera with a
                                 *   depth */
    int32_t fog_first;          /**< Index of the first fog volume of the view in the packet */
    int32_t fog_count;          /**< Fog volumes the view draws, back to front, filled by the
                                 *   fog volume extract for a lit view with
                                 *   LightSettings.fog_volumes */
    float fog_distance;         /**< LightSettings.fog_distance of the view, filled with its
                                 *   fog volumes, resolved by box_render_fog_distance */
    ViewDebug debug;            /**< View.debug, copied by a capture of the camera of a view;
                                 *   all zero for the other captures (probes, reflections,
                                 *   bakes, no view), which draw no debug pass */
    int32_t debug_box_first;    /**< Index of the first box of the view in the debug boxes of
                                 *   the packet */
    int32_t debug_box_count;    /**< Boxes of the spatial index trees the view draws (BvhDebug),
                                 *   copied by a capture of the camera of the view */
    int32_t debug_pose_first;   /**< Index of the first pose of the view in the debug poses of
                                 *   the packet */
    int32_t debug_pose_count;   /**< Poses the boxes of the view index, relative to the render
                                 *   origin: the world first and then one per mover tree
                                 *   (BvhDebug.mover_trees), 0 without boxes */
    int32_t portal_debug_first; /**< Index of the first box of the view in the portal debug boxes
                                 *   of the packet (PortalDebug) */
    int32_t portal_debug_count; /**< Boxes of the lines of its portal world, 0 without */
    int32_t portal_pose_first;  /**< Index of the first pose of those boxes in the portal debug
                                 *   poses of the packet */
    int32_t portal_pose_count;  /**< Poses of those boxes */
    LodSettings lod;            /**< View.lod resolved by box_render_lod_settings, all zero
                                 *   (every shape at full detail) without a view */
    uint32_t features;          /**< BOX_RENDER_FEATURE_* features: those of its scene, without
                                 *   the lighting ones its LightSettings turn off, and the depth
                                 *   prepass */
    uint32_t scene_features;    /**< BOX_RENDER_FEATURE_* features of its scene: its lighting
                                 *   features and the features of every MeshShader it has */
    box_render_mesh_shader_t shaders[BOX_RENDER_MESH_SHADERS_MAX]; /**< The mesh shaders of its
                                 *   scene, whose pipelines the backend requests before a
                                 *   shape needs them (box_gpu_draw_prewarm) */
    int32_t shader_count;       /**< Mesh shaders in shaders */
    int32_t planar_first;       /**< Index of the first planar reflection of the view in the
                                 *   packet */
    int32_t planar_count;       /**< Planar reflections the view renders, nearest first, at most
                                 *   BOX_PLANAR_REFLECTION_MAX */
    int32_t portal_first;       /**< Index of the first vec4 of the portal visibility block of
                                 *   the view in the packet */
    int32_t portal_count;       /**< vec4 of that block, 0 for a view that does not cull by
                                 *   portals: its scene has no sectors or CullSettings.portals is
                                 *   off */
    int32_t sector_first;       /**< Index of the first vec4 of the shading block of the sectors of
                                 *   its scene (box_portal_shade_pack) in the packet's sectors */
    int32_t sector_count;       /**< vec4 of that block, 0 for a view whose scene has no sectors */
    bool sector_fog;            /**< The world has a SectorFog, which the background of a view with
                                 *   that block takes too */
    int32_t sector;             /**< Sector its eye is in, 0 for the outdoors, -1 for a view that
                                 *   does not cull by sectors */
    int32_t sunlit_first;       /**< Index of its first flag in the sunlit sectors of the packet */
    int32_t sunlit_count;       /**< Sectors of the portal index it flags, 0 for none */
    uint32_t sunlit_key;        /**< Key of the sectors whose casters its sun cascades render:
                                 *   0 for every sector, else a hash of the sunlit flags */
    int32_t mark_first;         /**< Index of its first portal mark in the packet */
    int32_t mark_count;         /**< Portal marks it draws into its stencil level by level, 0
                                 *   for a view that does not cull by portals */
    int32_t region_first;       /**< Index of the first portal region of the view in the
                                 *   packet, one per sector of the portal index */
    int32_t region_count;       /**< Portal regions of the view, 0 for a view without marks,
                                 *   whose batches never test the stencil */
    uint64_t outdoor_regions;   /**< Per region of a view with portal regions, whether its
                                 *   pixels see the outdoors: the sky and the other outdoor
                                 *   only draws test each of them */
    float window_depth;         /**< View z just past the farthest opening an eye in a sector looks
                                 *   outdoors through, 0 for none: between what is outdoors and the
                                 *   panes of the openings (box_draws_far_depth) */
    vec4 water_clip;            /**< Plane relative to the render origin on whose negative side
                                 *   the sea does not draw in sectors, all zero for none: the
                                 *   opening the eye stands in, facing the outdoors */
    vec4 near_clip;             /**< Plane relative to the render origin it draws only the non
                                 *   negative side of, all zero for none: the far end of the warp
                                 *   a view is seen through, which cuts its fragments */
    float near_spill;           /**< How far bodies that pass that far end stick out of it, 0 when
                                 *   none does: near_clip cuts that much later where it sees them */
    vec3 spill_box[2];          /**< Corners of the box around them, like near_clip */
    int32_t region_base;        /**< Region of the sector of its eye in the stencil: 0, for a view
                                 *   through a warp one of its own */
    int32_t region_end;         /**< Region after its last one. The regions of the views through
                                 *   the warps of a view come after its own, and it counts them */
    int32_t opening_first;      /**< Index of the first of the BOX_RENDER_OPENING_VERTS vertices of
                                 *   the opening a view through a warp is seen in, at the far end,
                                 *   in the vertices of the portal marks */
    uint32_t opening_parent;    /**< Stencil value around that opening, in the outer view */
    bool sealed;                /**< Its portals are frozen and cull, and the camera they froze
                                 *   from saw no outdoors: it draws nothing only seen there */
    uint32_t stencil_clear;     /**< Stencil value its passes clear to: the region of the sector
                                 *   of its eye, BOX_RENDER_STENCIL_DRY when it sees no water */
    uint32_t impostor;          /**< BOX_RENDER_IMPOSTOR_* channel of an impostor frame the view
                                 *   renders unlit, 0 for any other view */
    bool history_reset;         /**< The View has HistoryReset this frame, so its history is
                                 *   thrown away (box_render_history_update) */
    box_render_view_outline_t outline; /**< Outline of the View, filled by the draw extract
                                 *   (box_draws_send_outlines), also for a capture of its
                                 *   camera */
} box_render_view_t;

/** Get the settings of the camera a view culls with.
 *
 * @param v The view
 * @return The settings of its frozen camera, else of its camera
 */
static inline const Camera* box_render_view_cull_camera(
    const box_render_view_t *v)
{
    return v->freeze.enabled ? &v->freeze.camera_data : &v->camera_data;
}

/** Get the world transform of the camera a view culls with.
 *
 * @param v The view
 * @return The columns of the transform of its frozen camera, else of its camera
 */
static inline vec4* box_render_view_cull_transform(
    const box_render_view_t *v)
{
    return ECS_CONST_CAST(vec4*,
        v->freeze.enabled ? v->freeze.camera_transform : v->camera_transform);
}

/** Get the view matrix of the camera a view culls with.
 *
 * @param v The view
 * @return The columns of the view matrix of its frozen camera, else of its camera
 */
static inline vec4* box_render_view_cull_matrix(
    const box_render_view_t *v)
{
    return ECS_CONST_CAST(vec4*, v->freeze.enabled ? v->freeze.view_matrix : v->view_matrix);
}

#define BOX_RENDER_IMPOSTOR_NORMAL (2u)
#define BOX_RENDER_IMPOSTOR_DEPTH (3u)

/** Description of a BOX_RENDER_TARGET create or update: the size and kind of a surface */
typedef struct box_render_target_desc_t {
    void *layer;            /**< CAMetalLayer of a window, NULL for an offscreen texture */
    int32_t width;          /**< Width of the presented image in pixels */
    int32_t height;         /**< Height of the presented image in pixels */
    int32_t render_width;   /**< Width the views render at, after the resolution scale */
    int32_t render_height;  /**< Height the views render at, after the resolution scale */
    int32_t point_width;    /**< Width in points cameras are sized by, the width when 0 */
    int32_t point_height;   /**< Height in points cameras are sized by, the height when 0 */
    bool vsync;             /**< A window presents with vertical sync */
    float refresh;          /**< Refresh rate in Hz of the display of a window, 0 unknown */
    bool texture;           /**< Materials sample the image, so it renders before other targets */
} box_render_target_desc_t;

/** vec4 of per vertex data per vertex of the data stream of a mesh with data: data0 to data3
 * (box_mesh_t.data then data_upper, zero without it) */
#define BOX_RENDER_DATA_VECS (4)

/** Description of a BOX_RENDER_MESH create, followed by its vertices and its indices.
 *
 * The vertices are box_vertex_t, the indices uint32_t with three per counter-clockwise
 * triangle. A mesh does not change under its handle; it is destroyed and created again.
 */
typedef struct box_render_mesh_desc_t {
    uint32_t surface_asset_count; /**< Surface asset vec4s after the indices */
    uint32_t vertex_count;  /**< Vertices after the description */
    uint32_t index_count;   /**< Indices after the vertices */
    uint32_t data;          /**< 1 when BOX_RENDER_DATA_VECS vec4 of per vertex data per vertex
                             *   (box_mesh_t.data and data_upper) follow the surface assets,
                             *   uploaded as their own vertex stream; else 0 and none is bound */
} box_render_mesh_desc_t;

/** Neighbor of an edge on the border of a mesh, in its edge adjacency */
#define BOX_RENDER_EDGE_NONE (0xFFFFFFFFu)

/** A BOX_RENDER_MESH_EDGES upload for debug_wire.wgsl. Mesh indices follow the header, then the
 * vertex across the edge opposite each corner or BOX_RENDER_EDGE_NONE for a border.
 *
 * Edges are matched by the positions of their vertices, welded within a tiny distance, so the
 * vertices a face or a uv seam duplicates still join. The main thread sends it once for a mesh
 * a view with a wireframe draws, after the mesh; the backend releases it with the mesh.
 */
typedef struct box_render_mesh_edges_t {
    uint32_t index_count;   /**< Indices of the mesh, then as many neighbors */
} box_render_mesh_edges_t;

/** Description of a BOX_RENDER_TEXTURE create, followed by its RGBA8 pixels row by row, its R8
 * pixels for a single channel texture, or the texels of the image of a texture graph.
 *
 * The first row is the top of the image, at v 0. Creating an existing handle replaces the
 * image; the backend generates the mip levels. A single channel texture is sampled as
 * (r, 0, 0, 1) by every layer, without sRGB decoding.
 */
typedef struct box_render_texture_desc_t {
    uint32_t width;         /**< Width in pixels */
    uint32_t height;        /**< Height in pixels */
    bool single_channel;    /**< The pixels are R8, one byte each; false for an update */
    bool base_only;             /**< Whether only the base mip is required */
    bool graph;             /**< The texels are the image of a texture graph read from its file,
                             *   which the backend stores as the evaluation of the graph does */
    uint32_t format;        /**< TextureGraphFormat of the texels of a graph image */
} box_render_texture_desc_t;

/** Description of a BOX_RENDER_TEXTURE update, followed by the RGBA8 pixels of its region row
 * by row.
 *
 * An update writes a region of a texture that has one mip level, such as a page of a glyph
 * atlas. When the handle has no texture of the given size, the backend first creates one that is
 * cleared to zero.
 */
typedef struct box_render_texture_region_t {
    box_render_texture_desc_t texture; /**< Width and height of the whole texture */
    uint32_t x;             /**< Left column of the region */
    uint32_t y;             /**< Top row of the region, 0 at the top of the image */
    uint32_t width;         /**< Columns of the region */
    uint32_t height;        /**< Rows of the region */
} box_render_texture_region_t;

/** How a buffer is used, flags of box_render_buffer_desc_t */
typedef enum box_render_buffer_usage_t {
    BOX_RENDER_BUFFER_INSTANCE = 1 << 0, /**< Per instance vertex data of batches */
    BOX_RENDER_BUFFER_STORAGE = 1 << 1,  /**< Read and written by compute shaders */
    BOX_RENDER_BUFFER_UNIFORM = 1 << 2,  /**< Bound as uniforms */
    BOX_RENDER_BUFFER_COPY = 1 << 3,     /**< Source of GPU copies (box_render_copy_t), such as
                                          *   an instance page whose runs move */
    BOX_RENDER_BUFFER_KEEP = 1 << 4      /**< A create that replaces a buffer of the handle
                                          *   copies the bytes both have from the old buffer,
                                          *   which needs BOX_RENDER_BUFFER_COPY */
} box_render_buffer_usage_t;

/** The area of a ClipChildren element as shape2d.wgsl reads it from the clip buffer.
 *
 * The rows map a world position into the local XY plane of the element, where the area is a
 * rounded rectangle on the origin. A 2D instance holds its clip index in ids[0] of its shading
 * (0 for none, index 0 of the buffer is unused) and a clip the index of the clip it is nested in.
 */
typedef struct box_render_clip_t {
    float x[4];             /**< First row of the inverse world transform of the element */
    float y[4];             /**< Second row of the inverse world transform of the element */
    float area[4];          /**< Half width, half height, corner radius, index of the parent clip */
} box_render_clip_t;

/** The plane record of a layer group in the clip buffer (render/plane.c): the plane of its
 * anchor, the topmost 2D shape of the group, which shape2d.wgsl moves the vertices of every layer
 * of the group onto. A 2D instance holds its index in plane[0] of its shading.
 *
 * The layers are coplanar, but each world transform rounds to f32 on its own: far from the local
 * origin a layer stands off its anchor along the normal by more than the rank lift of shape2d.
 * On the one plane of the anchor every layer has its depth, and the rank alone orders them.
 */
typedef struct box_render_plane_t {
    float point[4];         /**< Origin of the anchor in the local frame, w 0 */
    float normal[4];        /**< Unit normal of the plane, w 0; zero when the X and Y axes of the
                             *   anchor span no plane */
    float unused[4];        /**< 0 */
} box_render_plane_t;

/** The header of the polygon record of a Polygon2D, which fs_polygon of shape2d.wgsl reads from
 * the clip buffer, followed by its edges in chunks of BOX_RENDER_POLYGON_CHUNK_RECORDS records.
 *
 * Every vec4 of a chunk after its first is an edge, its start x, y and end x, y in the local
 * units of the polygon. The first vec4 is the bounds of the edges of the chunk, which lets a
 * fragment skip chunks too far to be nearest that its ray does not cross.
 *
 * The chunks hold BOX_RENDER_POLYGON_CHUNK_EDGES edges, the last fewer.
 */
typedef struct box_render_polygon_t {
    float bounds[4];        /**< Center x, y and half width, half height of the bounds */
    float shape[4];         /**< Edges, half the width of a stroke (0 for a filled polygon),
                             *   0, 0 */
    float unused[4];        /**< 0 */
} box_render_polygon_t;

/** Clip records of a chunk of the edges of a polygon record */
#define BOX_RENDER_POLYGON_CHUNK_RECORDS (5)

/** Edges of a chunk of a polygon record: three per clip record, but for its bounds */
#define BOX_RENDER_POLYGON_CHUNK_EDGES (3 * BOX_RENDER_POLYGON_CHUNK_RECORDS - 1)

/** Clip records a polygon record of a number of edges takes, its header included */
#define BOX_RENDER_POLYGON_RECORDS(edges) (1 + BOX_RENDER_POLYGON_CHUNK_RECORDS * \
    (((edges) + BOX_RENDER_POLYGON_CHUNK_EDGES - 1) / BOX_RENDER_POLYGON_CHUNK_EDGES))

/** The nine parts of a sliced Image (ImageSlice) as fs_slice of shape2d.wgsl reads them from
 * two consecutive records of the clip buffer, the index of the first in uv.x of the shading.
 *
 * Positions are fractions of the element from its top left, as the uv of the quad.
 */
typedef struct box_render_slice_t {
    float x[4];             /**< Column edges: 0, the end of the left corners, the start of the
                             *   right corners, 1 */
    float y[4];             /**< Row edges, down */
    float u[4];             /**< Texture u at the column edges */
    float v[4];             /**< Texture v at the row edges */
    float period[4];        /**< Lengths the tiled parts repeat at, 0 for a stretched part: top
                             *   and bottom edges along x, left and right edges along y, the
                             *   center along x and y */
    float flags[4];         /**< x 1 for a hollow center, the others 0 */
} box_render_slice_t;

/** Description of a BOX_RENDER_BUFFER create; creating an existing handle replaces it */
typedef struct box_render_buffer_desc_t {
    uint64_t size;          /**< Bytes of the buffer */
    uint32_t usage;         /**< box_render_buffer_usage_t flags */
} box_render_buffer_desc_t;

/** Transform of an instance, the hot stream of an instance page that moved instances upload: the
 * three rows of the affine model matrix, the world transform with the instance scale, row r is
 * (m[0][r], m[1][r], m[2][r], m[3][r]). The shaders derive the normal matrix from it.
 *
 * A world record (cell[3] 1) has its translation relative to the corner of a cell of the grid of
 * BOX_RENDER_ORIGIN_CELL, so it stays precise anywhere in a large world and does not depend on the
 * render origin.
 *
 * The shaders add cell * BOX_RENDER_ORIGIN_CELL minus the origin of the pass (instance_model of
 * instance.wgsl). Other records (cell[3] 0), such as transforms relative to a mover or a texture
 * frame, are used as they are.
 */
typedef struct box_render_transform_t {
    vec4 rows[3];           /**< Rows of the model matrix, the fourth row is (0, 0, 0, 1) */
    int32_t cell[4];        /**< Cell of a world record in xyz, w 1 for a world record */
} box_render_transform_t;

/** Flag of a record with a VertexOcclusion whose channel is 0..7 (box_render_material_t.flags) */
#define BOX_RENDER_OCCLUSION_PRESENT (1u << 7)

/** Bit of the flags at which the data channel of a VertexOcclusion record starts, 3 bits */
#define BOX_RENDER_OCCLUSION_CHANNEL_SHIFT (8)

/** Flag of a record with a WindSway (MeshShader.wind) */
#define BOX_RENDER_WIND_PRESENT (1u)

/** Flag of a WindSway record with pivots (WindSway.pivots): a mesh with per vertex data sways
 * about the pivots in its data */
#define BOX_RENDER_WIND_PIVOTS (1u << 6)

/** Flag of a WindSway record with pivots and foliage (WindSway.foliage): the pivots read only
 * data0, a vertex turns about its pivot with a stiffness of 0 and without its parent */
#define BOX_RENDER_WIND_FOLIAGE (1u << 11)

/** Flag of a WindSway record with a local base (WindSway.local_base): wind_base is a height
 * above the origin of the shape rather than a world Y relative to the render origin */
#define BOX_RENDER_WIND_LOCAL (1u << 12)

/** Surface parameters of an instance, the stream of an instance page that changes with its
 * ShapeSurface: the parametric surface the vertex shaders read (surface.wgsl).
 *
 * Only the batches of shapes with a parametric surface (box_draw_key_t.surface) have the stream,
 * in the pages from BOX_RENDER_BUFFER_FIRST_SURFACE; a plain mesh has no record, and the vertex
 * shaders leave its surface zero.
 *
 * p[0].x is the surface kind and p[22], p[23] the center and half extent of its local bounds. */
typedef struct box_render_surface_t {
    vec4 p[BOX_SURFACE_VECTORS]; /**< Surface words, as box_surface_data_t.p */
} box_render_surface_t;

/** Compute pass that copies changed instances from the change buffer into their slots of one
 * stream of an instance page.
 *
 * The segment at offset holds BOX_RENDER_SCATTER_HEADER words (count, words per instance of
 * the stream) followed by count entries of a slot index and the words of the instance.
 */
typedef struct box_render_scatter_t {
    uint32_t buffer;        /**< Handle of the stream of the instance page the slots are in, one
                             *   scatter per page, stream and frame */
    uint32_t changes;       /**< Handle of the buffer holding the segment */
    uint32_t offset;        /**< Byte offset of the segment, a BOX_RENDER_SCATTER_ALIGN multiple */
    uint32_t size;          /**< Bytes of the segment */
    uint32_t count;         /**< Instances the segment holds */
} box_render_scatter_t;

/** Placement of the instances of a mover page in the world, after the scatters.
 *
 * The compose pass writes the transform of every slot times the transform of its mover (and the
 * frame record of the slots with BOX_RENDER_MOVER_FRAME) into the buffers the passes bind for the
 * page. */
typedef struct box_render_compose_t {
    uint32_t page;          /**< Handle of the transform stream of the mover page */
    uint32_t count;         /**< Slots placed, from slot 0 */
} box_render_compose_t;

/** Byte alignment of the offsets and sizes of a copy between buffers, the copy alignment of
 * WebGPU */
#define BOX_RENDER_COPY_ALIGN (4)

/** Bytes the copies of one packet move at most together: the backend copies those within one
 * buffer, or that read what another copy writes, through one staging buffer, below the 256 MiB
 * buffer size every WebGPU device supports */
#define BOX_RENDER_COPY_MAX ((uint64_t)128 << 20)

/** GPU copy of bytes from one buffer into another or into the same one, such as the instances
 * of a run of an instance page that moved to another run.
 *
 * The copies of a packet run after its resources and before its uploads and scatters. Every
 * copy reads its source as it was before the copies of the packet, so one copy may write where
 * another reads, and source and destination may overlap.
 *
 * Offsets and sizes are BOX_RENDER_COPY_ALIGN multiples, the sizes of a packet add up to at most
 * BOX_RENDER_COPY_MAX, and the source has BOX_RENDER_BUFFER_COPY.
 */
typedef struct box_render_copy_t {
    uint32_t src;           /**< Handle of the buffer read */
    uint32_t src_offset;    /**< Byte offset in it */
    uint32_t dst;           /**< Handle of the buffer written */
    uint32_t dst_offset;    /**< Byte offset in it */
    uint32_t size;          /**< Bytes copied */
} box_render_copy_t;

#define BOX_RENDER_GRASS_FAR_COVER_MAX (0.97f)

/** Description of a BOX_RENDER_SHADER create or update, followed by its code and its label.
 *
 * The preprocessed WGSL code and the label each end with a terminator that their size counts.
 */
typedef struct box_render_shader_desc_t {
    uint32_t code_size;     /**< Bytes of the code after the description */
    uint32_t label_size;    /**< Bytes of the label after the code */
    int32_t revision;       /**< Revision of the code, reported back with the compile result */
} box_render_shader_desc_t;

/** Outcome of the compilation of a shader module, produced on the render thread */
typedef struct box_render_shader_result_t {
    uint32_t handle;        /**< Handle of the shader */
    int32_t revision;       /**< Revision of the code that was compiled */
    char *message;          /**< Error text, NULL when the module compiled, freed by the caller */
} box_render_shader_result_t;

/** A target the frame renders into and presents, optionally captured to a PNG file */
typedef struct box_render_target_t {
    uint32_t handle;        /**< Handle of the BOX_RENDER_TARGET resource */
    ecs_entity_t view_root; /**< Parent of the views the target renders, 0 for every view */
    float clear[4];         /**< Linear color the target is cleared to before the views */
    uint32_t capture;       /**< Offset of the PNG path in the packet data */
    uint32_t capture_size;  /**< Bytes of the path with its terminator, 0 when not captured */
    bool exclusive;         /**< Renders only the views whose target is this handle */
    bool on_demand;         /**< Its views draw only in the frames that change what they show
                             *   and while their temporal passes settle (SurfaceRedrawOnChange) */
    bool changed;           /**< The target itself changed in the frame: it was created, resized
                             *   or reconfigured, so an on_demand target draws its views */
    bool keep;              /**< Its views do not draw in this packet: the image keeps the last
                             *   frame they drew, and what the backend keeps for them stays */
} box_render_target_t;

/** Check whether a target of a packet renders a view: the views whose target is its handle,
 * else for a target with a view_root its children, else the views no view_root claims.
 *
 * @param frame The target of the packet
 * @param v The view
 * @return Whether the target renders the view
 */
static inline bool box_render_target_has_view(
    const box_render_target_t *frame,
    const box_render_view_t *v)
{
    bool assigned = v->target || frame->exclusive;
    bool root = frame->view_root ? v->parent == frame->view_root : !v->claimed;

    return assigned ? v->target == frame->handle : root;
}

/** Bytes of the name of a task of the startup progress, its terminator included */
#define BOX_RENDER_PROGRESS_NAME (64)

/** A task of the startup progress, which the backend draws over the targets that are not
 * exclusive nor render into a texture, without shaders, fonts or scripts of the engine */
typedef struct box_render_progress_t {
    char name[BOX_RENDER_PROGRESS_NAME]; /**< What the task is, cut to fit */
    int32_t done;           /**< Units done */
    int32_t total;          /**< Units in all, 0 when unknown */
    bool blocking;          /**< The task blocks the scene */
} box_render_progress_t;

/** Instanced draw of one mesh with one pipeline, drawn by the views of its scene.
 *
 * Opaque batches come first in a packet; the blended instances follow as draws of one view,
 * sorted back to front, so they draw after the opaque ones in the order of the packet. Alpha
 * tested opaque batches (cutout) are opaque batches.
 *
 * The batches of 2D shapes and glyphs are ordered: the views of their scene draw them as the runs
 * of the packet (box_render_run_t).
 */
typedef struct box_render_batch_t {
    int32_t view;               /**< Index of the view that draws it, -1 for every view */
    bool ordered;               /**< The instances are 2D shapes or glyphs, drawn only as the
                                 *   runs of the packet that point at the batch, in their order */
    ecs_entity_t scene;         /**< Scene root of the instances, 0 for the default scene */
    uint32_t pipeline;          /**< Shader handle of the pipeline */
    uint32_t depth;             /**< Shader handle of the depth prepass of a mesh: the depth
                                 *   module of its MeshShader, the terrain shader for a tile */
    uint32_t blend;             /**< BlendMode of the pipeline, Opaque writes depth */
    uint32_t back_face;         /**< BackFaceMode of the pipeline, BackFaceCull culls */
    bool clip_only;             /**< Apply shape cuts without an alpha test */
    bool cutout;                /**< The pipeline alpha tests against the cutoff of the
                                 *   instances (AlphaCutoff), in the opaque pass after the
                                 *   plain opaque batches and in the shadow pass */
    bool transmissive;          /**< The instances have Transmission: a blended draw of a view
                                 *   whose pipeline does not blend nor write depth and samples
                                 *   the snapshot of the opaque image of the view */
    bool water;                 /**< The instances have Water: transmissive too, drawn with a
                                 *   mesh shader with water, which binds foam as its foam
                                 *   texture */
    bool atmosphere;            /**< Blended layers around a planet's ground, such as clouds, that
                                 *   draw before the atmosphere shells, which haze them with the
                                 *   ground; the other blended instances of the view draw after */
    bool shadow;                /**< The instances cast shadows, false for NoShadow */
    bool fixture;               /**< The instances are LightFixture shapes: the cull keeps them
                                 *   out of the tile of a light inside their world bounds. Only
                                 *   set with shadow */
    ecs_entity_t owner;         /**< Sector or portal that owns the instances, 0 for the outdoors
                                 *   (box_sector_owner) */
    ecs_entity_t actor;         /**< PortalActor that carries the instances through portals, 0
                                 *   for none */
    uint32_t sector;            /**< Owner code of the instances (box_sector_owner_code), 0 for
                                 *   instances every portal block sees: the cull draws them only
                                 *   where the portal traversal of a view sees one of its
                                 *   sectors */
    bool bake;                  /**< Static 3D instances without NoBake of a scene with LightBake or
                                 *   ReflectionBake, drawn by the captures */
    bool carried;               /**< Opaque 3D instances without NoBake that a mover carries,
                                 *   drawn by the captures of a sector grid (bake_sector.c) */
    bool box_shadow;            /**< The instances are the shadows of 2D shapes (BoxShadow),
                                 *   drawn with the fs_shadow entry point of the 2D shape shader */
    bool slice;                 /**< The instances are Rects with an ImageSlice, drawn with the
                                 *   fs_slice entry point of the 2D shape shader */
    bool polygon;               /**< The instances are Polygon2D shapes or their shadows,
                                 *   drawn with the polygon vertex stage of the 2D shape shader
                                 *   and fs_polygon, or fs_shadow_polygon for the shadows */
    uint32_t features;          /**< BOX_RENDER_FEATURE_* features the instances draw with: the
                                 *   lighting ones of their scene and those of their mesh
                                 *   shader, 0 for other pipelines than the mesh shaders */
    bool texture_blend;         /**< The instances have a TextureBlend: the texture_blend variant
                                 *   of the mesh pipeline samples the layers of its binding in
                                 *   place of the albedo, ORM and normal textures */
    bool surface;               /**< The instances are parametric surfaces, drawn with the
                                 *   surface variants of the vertex stages of the mesh and shadow
                                 *   shaders */
    bool wind;                  /**< The instances have a WindSway and a mesh shader with wind:
                                 *   the vertex stage of every pass moves the vertices by the
                                 *   WindSway of their material */
    float wind_reach;           /**< Largest world distance the WindSway of an instance moves a
                                 *   vertex in the wind of the frame, which the cull pass grows
                                 *   the world box of each instance by; 0 without wind */
    bool moving;                /**< The instances have DynamicTransform, move with a mover or
                                 *   follow a skin, so they may change in every frame */
    float range[3];             /**< DrawRange near, far and fade of the instances, all 0 for none:
                                 *   the cull pass drops those out of range and the passes
                                 *   dither the fades */
    float view_height;          /**< Orthographic height at the impostor transition */
    float range_limit;          /**< Original far limit of the draw range */
    bool impostor;              /**< Impostor cards (ImpostorDraw), drawn by every pass with the
                                 *   _impostor entry points of its shader: the card from per vertex
                                 *   data, albedo, depth and normal atlases from textures 0, 2, 3 */
    bool placed;                /**< The instances are records of GPU placement without
                                 *   entities, which a pooled draw may draw with the placed
                                 *   batches of other meshes */
    uint32_t terrain_grid;      /**< Whether the mesh is a terrain grid */
    uint32_t mesh;              /**< Mesh handle */
    float lod_pixels;           /**< Projected size threshold for detail selection */
    float lod_radius;           /**< Common instance radius for projecting detail */
    uint32_t lods[BOX_LOD_LEVELS_MAX]; /**< Mesh handle per level of detail of an opaque 3D batch,
                                 *   else 0: lods[0] is mesh, a level that does not reduce repeats
                                 *   the one before; 0 past the levels in use (LodSettings) */
    uint32_t textures[BOX_RENDER_TEXTURE_SLOTS]; /**< Texture handles of the layers, 0 for none */
    uint32_t foam;              /**< Texture handle of the Water.foam_texture of a water batch,
                                 *   0 for none */
    uint32_t height;            /**< Texture handle of the PbrTextures.height of a batch that
                                 *   draws with parallax, 0 for none */
    bool texture_layers;        /**< The instances have TextureLayers and a mesh shader with
                                 *   texture_layers: the layers variants of the mesh pipelines
                                 *   apply the layers of its binding over the surface */
    uint32_t wrap;              /**< TextureWrap of the samplers */
    uint32_t binding;           /**< Handle of the BOX_RENDER_BINDING of its textures, foam, wrap,
                                 *   TextureBlend and TextureLayers, 0 for a batch that binds
                                 *   none, which binds the defaults */
    uint32_t instances;         /**< Handle of the transform stream of the instance page
                                 *   holding the instance data; its other streams follow */
    uint32_t first_instance;    /**< First slot in the instance page, unused when listed */
    bool bounded;               /**< The instances are parametric surfaces whose local bounds
                                 *   are center and extent instead of the bounds of the mesh */
    float center[3];            /**< Center of the local bounds of every instance when bounded */
    float extent[3];            /**< Half size of the local bounds of every instance when bounded */
    uint32_t instance_count;    /**< Instances to draw */
    bool listed;                /**< The instances are the slots at slots, not a range */
    uint32_t slots;             /**< Data offset of instance_count uint32_t page slots in draw
                                 *   order */
    bool bounds;                /**< min, max and radius hold the world bounds of the instances,
                                 *   only for opaque mesh batches when a view of the packet culls
                                 *   by them (box_render_view_cull_t.bounds) */
    float min[3];               /**< Minimum corner of the world box around the world box the
                                 *   cull pass computes for each instance, padded for rounding */
    float max[3];               /**< Maximum corner of that box */
    float radius;               /**< Largest radius of the world box of an instance, the size
                                 *   the cull pass tests, padded for rounding */
    bool screened;              /**< screen holds the bounds of the instances of a blended draw
                                 *   of a view in its image plane (box_draws_screen_bounds), false
                                 *   for a draw that may cover the whole view */
    float screen[4];            /**< Minimum x and y, then maximum x and y of those bounds: of
                                 *   view space x and y over -z for a perspective camera, of view
                                 *   space x and y for an orthographic one */
} box_render_batch_t;

/** Consecutive slots of an ordered batch (box_render_batch_t.ordered) that draw one after
 * another.
 *
 * The runs of a packet are the draw order of the 2D shapes and glyphs of each scene, the runs of
 * one scene consecutive, which every view of the scene draws after its opaque batches and before
 * its blended draws. */
typedef struct box_render_run_t {
    int32_t batch;              /**< Index of the ordered batch in the packet */
    uint32_t first;             /**< First slot in the instance page of the batch */
    uint32_t count;             /**< Slots of the run */
} box_render_run_t;

/** Check whether the instances of a batch have a DrawRange: a near or a far distance.
 *
 * @param b The batch
 * @return Whether the passes dither its fades and the cull pass culls its instances by their
 * range
 */
static inline bool box_render_batch_ranged(
    const box_render_batch_t *b)
{
    return box_render_is_mesh(b->pipeline) && (b->range[0] > 0.0f || b->range[1] > 0.0f);
}

/** The Wind of a frame as the WindSway records pack it (box_render_wind_frame) */
typedef struct box_render_wind_t {
    float direction[2];     /**< Normalized world X and Z the wind blows toward */
    float offset[2];        /**< Wrapped world X and Z offset of the gust field */
    float speed;            /**< World units per second, 0 when calm or without a Wind */
    float gust;             /**< Gust, clamped to 0..1 */
    float frequency;        /**< 1 over the gust scale, gust patches per world unit */
    float sway;             /**< Phase of the sway, 0..1 */
    double time;            /**< Seconds the wind was advanced */
    double clock;           /**< WindStatus.clock, the clock of the flutter and branches */
} box_render_wind_t;

/** Who the changes an extract appends to a packet count for: the views of which scenes draw
 * again when their target redraws on change (box_render_target_t.on_demand) */
typedef enum box_render_redraw_mode_t {
    BOX_RENDER_REDRAW_ALL = 0,  /**< Every scene, what a change counts for unless told */
    BOX_RENDER_REDRAW_SCENE,    /**< The scene of box_render_packet_t.redraw_scene */
    BOX_RENDER_REDRAW_NONE      /**< No scene: the extract tells what changed itself */
} box_render_redraw_mode_t;

/** Vectors of a packet, box_render_packet_t.vecs */
#define BOX_RENDER_PACKET_VECS (50)

/** Everything the renderer needs of one frame, filled on the main thread.
 *
 * The vectors keep their storage when the packet is reused, so a frame that needs no more
 * than an earlier one does not allocate. Resources apply first, then the copies, then uploads,
 * then the scatters, then every target is cleared, drawn by its views and presented.
 */
typedef struct box_render_packet_t {
    int64_t frame;          /**< Frame the packet was extracted in */
    double time;            /**< World time at the end of the frame, in seconds */
    double origin[3];       /**< Render origin of the
                             *   frame, which the world space patterns of the shaders add */
    box_render_wind_t wind; /**< Wind of the frame, set by the first system of RenderExtract
                             *   once the Wind advanced */
    float delta;            /**< Seconds the frame advanced the world */
    double game_time;       /**< Game time at the end of the frame, box_game_time */
    float game_delta;       /**< Seconds the frame advanced the game, box_game_delta */
    double effect_time;     /**< Effect time at the end of the frame, box_effect_time */
    float effect_delta;     /**< Seconds the frame advanced the effects, box_effect_delta */
    float fps;              /**< Frame rate cap of the frame, box_app_fps, 0 uncapped */
    bool headless;          /**< App.headless: the frame waits for the pipelines it draws
                             *   with, so its output does not depend on how long they take */
    double render_ms;           /**< Render time estimate in milliseconds */
    box_terrain_work_t terrain_work; /**< Terrain work submitted with this packet */
    bool spread;            /**< The frame does not wait for its loads (a window, or
                             *   App.async_loads): the texture graphs to evaluate are spread
                             *   over the frames (box_gpu_texture_graphs_evaluate) */
    bool startup;           /**< The startup progress shows, a panel with the tasks of progress
                             *   over the targets that are not exclusive nor textures */
    bool vsync;             /**< A window target of the frame presents with vsync */
    bool shadow_recorded;   /**< shadow_regions holds every shadow caster that changed since
                             *   the last packet, false when the draw extract did not record
                             *   them, which empties the caches of the cascades */
    float refresh;          /**< Refresh rate in Hz of the display of that window, 0 unknown */
    uint32_t anisotropy;    /**< Anisotropic samples of the texture samplers, 1 to 16 */
    float transmission_roughness; /**< Largest roughness of the transmissive materials, which
                             *   bounds the mips of the opaque snapshot that render */
    float diffuse_thickness; /**< Largest DiffuseTransmission.thickness of the materials, how
                             *   far behind a surface its shadow lookups read */
    int64_t texture_graph_budget; /**< Bytes the cache of the texture graph values holds at
                             *   most (TextureGraphCache.budget), 0 for the default */
    union {                 /**< The vectors, by name or as vecs */
        struct {            /**< The vectors by name */
            ecs_vec_t resources;    /**< box_render_resource_t in the order they were made */
            ecs_vec_t uploads;      /**< box_render_upload_t in the order they were made */
            ecs_vec_t scatters;     /**< box_render_scatter_t, run after the uploads */
            ecs_vec_t composes;     /**< box_render_compose_t, run after the scatters */
            ecs_vec_t copies;       /**< box_render_copy_t, run after the resources and before
                                     *   the uploads */
            ecs_vec_t views;        /**< box_render_view_t in render order */
            ecs_vec_t batches;      /**< box_render_batch_t */
            ecs_vec_t runs;         /**< box_render_run_t, the runs of the ordered batches in
                                     *   draw order, grouped by scene */
            ecs_vec_t targets;      /**< box_render_target_t in the order they render */
            ecs_vec_t effects;      /**< box_render_effect_t, the effect passes of the views */
            ecs_vec_t bakes;        /**< box_render_bake_batch_t, the probe captures of the frame */
            ecs_vec_t probes;       /**< box_render_probe_capture_t of the bake and reflection
                                     *   batches */
            ecs_vec_t reflections;  /**< box_render_reflect_batch_t, the reflection captures of
                                     *   the frame */
            ecs_vec_t particles;    /**< box_render_particle_pool_t, simulated after the scatters */
            ecs_vec_t shadow_atlases; /**< box_render_shadow_atlas_t, the atlases with tiles */
            ecs_vec_t shadow_tiles; /**< box_render_shadow_tile_t of those atlases */
            ecs_vec_t shadow_regions; /**< box_render_shadow_region_t, the regions the shadow
                                     *   casters that changed since the last packet covered
                                     *   before and after, which the cascades render again */
            ecs_vec_t fog_volumes;  /**< box_render_fog_volume_t, the fog volumes of the views */
            ecs_vec_t planet_atmospheres; /**< box_render_planet_atmos_t, the planet atmosphere
                                     *   shells of the views */
            ecs_vec_t star_fields;  /**< box_render_star_field_t, the star fields of the views */
            ecs_vec_t planet_lights; /**< box_render_planet_light_t, the planets whose sun the
                                     *   mesh instances with a planet light slot are lit by */
            ecs_vec_t planar_reflections; /**< box_render_planar_t, the planar reflections of the
                                     *   views */
            ecs_vec_t water_ripples; /**< box_render_water_ripples_t, the fields of WaterRipples,
                                     *   stepped before the targets */
            ecs_vec_t ripple_sources; /**< box_render_ripple_source_t of those fields */
            ecs_vec_t ripple_flows; /**< box_render_ripple_flow_t of those fields */
            ecs_vec_t water_spectra; /**< box_render_water_spectrum_t, the spectra of
                                     *   WaterSpectrum, evolved before the targets */
            ecs_vec_t impostor_blits; /**< box_render_impostor_blit_t, the impostor frames copied
                                     *   into their atlases after the targets rendered */
            ecs_vec_t impostor_reads; /**< box_render_impostor_read_t, impostor atlases written
                                     *   to PNG files after the blits */
            ecs_vec_t terrain_heights; /**< box_render_terrain_height_t, the heights of the
                                     *   terrain tiles that draw, copied after the texture graphs
                                     *   evaluated */
            ecs_vec_t terrain_stacks; /**< box_render_terrain_stack_t, the stacks of the terrain
                                     *   tiles with a biome (box_render_terrain_height_t.stack) */
            ecs_vec_t terrain_bakes; /**< box_render_terrain_bake_t, the terrain tiles that draw
                                     *   with a bake atlas */
            ecs_vec_t terrain_indices; /**< box_render_terrain_index_t of their terrains */
            ecs_vec_t terrain_samples; /**< box_render_terrain_sample_t, the terrains with
                                     *   TerrainSampled, bound after their heights were copied */
            ecs_vec_t pcg_batches;  /**< box_render_pcg_batch_t, the jobs of GPU placement of
                                     *   the pcg.Area entities, run after the terrains are bound */
            ecs_vec_t grasses;      /**< box_render_grass_t, the Grass entities, whose blades the
                                     *   lit views of their scene place and draw */
            ecs_vec_t debug_boxes;  /**< box_render_debug_box_t, the boxes of the spatial index
                                     *   trees of the views */
            ecs_vec_t debug_poses;  /**< mat4, the matrices that place the boxes of the views */
            ecs_vec_t portal_debug_boxes; /**< box_render_debug_box_t, the lines of the portal
                                     *   worlds of the views before box_render_debug_bvh copies
                                     *   them to the debug boxes */
            ecs_vec_t portal_debug_poses; /**< mat4, the matrices that place those boxes */
            ecs_vec_t portals;      /**< vec4, the portal visibility blocks of the views
                                     *   (box_portal_block_pack) */
            ecs_vec_t sectors;      /**< vec4, the shading blocks of the sectors of the views
                                     *   (box_portal_shade_pack) */
            ecs_vec_t sunlit;       /**< bool, per view per sector of the portal index whether the
                                     *   sun lights it (box_portal_shade_desc_t.sunlit), per
                                     *   box_render_place_t whether it shows the sector */
            ecs_vec_t portal_marks; /**< box_render_portal_mark_t, the portals the views mark in
                                     *   their stencil */
            ecs_vec_t portal_mark_verts; /**< vec4, vertices of the portal marks relative to the
                                     *   render origin, w 1 */
            ecs_vec_t portal_regions; /**< box_render_portal_region_t, per view and sector what the
                                     *   view sees of the sector */
            ecs_vec_t transitions;  /**< box_render_transition_record_t in the order they were
                                     *   made, empty in a world without Transition */
            ecs_vec_t progress;     /**< box_render_progress_t, the tasks of the startup progress
                                     *   while it shows */
            ecs_vec_t redraw_changed; /**< ecs_entity_t, the scenes whose content the extracts
                                     *   changed (box_render_redraw_scene), 0 for the default */
            ecs_vec_t redraw_live;  /**< ecs_entity_t, the scenes with content that moves with
                                     *   time in this frame (box_render_redraw_live) */
            ecs_vec_t data;         /**< Bytes the resources and uploads point into */
        };
        ecs_vec_t vecs[BOX_RENDER_PACKET_VECS]; /**< The vectors above, in their order */
    };
    int32_t generation;     /**< Backend generation the extract built it for, the ring drops a
                             *   packet of an older generation instead of rendering it */
    box_render_redraw_mode_t redraw_mode; /**< Who the changes appended next count for */
    ecs_entity_t redraw_scene; /**< The scene of BOX_RENDER_REDRAW_SCENE */
    bool redraw_all;        /**< A change of the frame counts for every scene */
    bool redraw_live_all;   /**< Content of every scene moves with time in this frame */
    int32_t data_idle;      /**< Resets in a row whose frame used little of a data block above
                             *   BOX_RENDER_DATA_KEEP, see BOX_RENDER_DATA_TRIM_RESETS */
    int32_t data_peak;      /**< Largest data of those frames, the size the block shrinks to */
    uint64_t shaders[BOX_RENDER_SHADER_WORDS]; /**< Bit h: the content of the packet runs the
                             *   engine shader of handle h, set as the content is appended */
} box_render_packet_t;

/** Record that the content of a packet runs an engine shader, which box.shader sends to the
 * backend once a packet uses it.
 *
 * @param p The packet
 * @param handle Handle of the shader, ignored when it is not an engine shader
 */
static inline void box_render_packet_use(
    box_render_packet_t *p,
    uint32_t handle)
{
    if (handle < BOX_RENDER_SHADER_BUILTIN_END) {
        p->shaders[handle / 64] |= 1ull << (handle % 64);
    }
}

/** Check whether the content of a packet runs an engine shader.
 *
 * @param p The packet
 * @param handle Handle of the shader
 * @return Whether box_render_packet_use recorded it
 */
static inline bool box_render_packet_uses(
    const box_render_packet_t *p,
    uint32_t handle)
{
    return handle < BOX_RENDER_SHADER_BUILTIN_END &&
        ((p->shaders[handle / 64] >> (handle % 64)) & 1);
}

/** A renderer: the only code that receives packets, always called from one thread.
 *
 * init runs before the first packet, render once per packet in frame order and fini after
 * the last; all three run on the render thread, or on the main thread when it renders.
 */
typedef struct box_render_backend_t {
    void *ctx;                  /**< State of the backend, passed to every callback */
    int (*init)(void*);         /**< Create the backend state, nonzero drops every packet */
    void (*render)(void*, const box_render_packet_t*); /**< Render a packet, valid until return */
    void (*fini)(void*);        /**< Release what init created */
    void (*free)(void*);        /**< Free ctx on the main thread, NULL when the caller owns it */
    void (*flush)(void*);       /**< Block until asynchronous work such as captures finished,
                                 *   on the render thread, NULL when there is none */
    bool (*lost)(void*);        /**< Check before a packet whether the device was lost, so the
                                 *   ring restarts the backend, NULL when it cannot tell */
    int32_t generation;         /**< Set by the ring, bumped at fini and on a new backend, as
                                 *   init runs after or during the next extract; a change makes
                                 *   the extract send everything again */
    bool cascade_lod;           /**< Detail selection for shadow cascades */
} box_render_backend_t;

#endif
