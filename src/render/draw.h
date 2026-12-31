/**
 * @file render/draw.h
 * @brief Instanced batches of the forward pass, shared by the change tracking and the extract.
 *
 * Shapes live in batches keyed by scene, mesh, pipeline, whether their transform and material
 * are dynamic, whether they cast shadows and whether they have a parametric surface, one
 * swap-removed slot per entity and at most the chunk of its store (box_draw_store_t.chunk).
 *
 * A batch owns a run of slots of an instance page (store.c), a buffer per stream, and a change
 * uploads only its streams. Only parametric surface pages have a surface stream (others bind a zero
 * record) and only frame pages a frame stream. A mesh shading is a tint, alpha and material slot.
 */

#ifndef BOX_RENDER_DRAW_H
#define BOX_RENDER_DRAW_H

#include "render.h"
#include "packet_transition.h"
#include "packet_material.h"
#include "packet_texture_graph.h"
#include "packet_water.h"
#include "stats.h"
#include "../geometry/shape2d.h"
#include "../texture/texture.h"
#include "../text/text.h"

/** Bytes of the largest buffer of an instance page: the 128 MiB storage binding every WebGPU
 * device supports. The backend requests the default limits, whose maxStorageBufferBindingSize
 * is this and whose maxBufferSize is larger, so a page buffer never exceeds either */
#define BOX_DRAWS_PAGE_BYTES (128u << 20)

/** Instances of one batch and slots of one instance page of the surface store, the smallest
 * chunk of any store: BOX_DRAWS_PAGE_BYTES over its largest stride, the surface stream.
 *
 * Each store derives its chunk from its own largest stride (box_draws_layout_chunk), so plain
 * mesh pages hold 128 MiB / 48 slots and 2D pages 128 MiB / 64 */
#define BOX_DRAWS_CHUNK ((uint32_t)(BOX_DRAWS_PAGE_BYTES / sizeof(box_render_surface_t)))

/** Slots the smallest run of a batch holds, and the smallest page buffer */
#define BOX_DRAWS_MIN_CAPACITY (16)

/** Slots every run and page buffer is a multiple of when it grows by half. Every stride is a
 * multiple of 4 bytes, so run offsets, copies and buffer sizes stay multiples of the 4 bytes
 * WebGPU requires (BOX_RENDER_COPY_ALIGN) */
#define BOX_DRAWS_GROW_ALIGN (4)

/** Buffers of an instance page at most, one per stream of its layout; the handles of a page
 * leave room for all of them, see BOX_RENDER_INSTANCE_STREAMS */
#define BOX_DRAWS_STREAMS (BOX_RENDER_INSTANCE_STREAMS)

/** Store of the instance pages of the plain mesh batches, without a parametric surface: the
 * transform and the shading stream, from BOX_RENDER_BUFFER_FIRST */
#define BOX_DRAWS_STORE_MESH (0)

/** Store of the instance pages of the 2D shape and glyph batches */
#define BOX_DRAWS_STORE_2D (1)

/** Store of the instance pages of the mesh batches with a parametric surface: every stream,
 * from BOX_RENDER_BUFFER_FIRST_SURFACE */
#define BOX_DRAWS_STORE_SURFACE (2)

/** Store of the instance pages of the plain mesh batches whose material uses MappingFrame: the
 * transform, the shading and the frame stream, without a surface stream (its stride 0), from
 * BOX_RENDER_BUFFER_FIRST_FRAME */
#define BOX_DRAWS_STORE_FRAME (3)

/** Store of the instance pages of the mesh batches with a parametric surface whose material uses
 * MappingFrame: every stream, from BOX_RENDER_BUFFER_FIRST_FRAME_SURFACE */
#define BOX_DRAWS_STORE_FRAME_SURFACE (4)

/** Store of the instance pages of the plain mesh batches whose shapes move with a mover: the
 * transform stream relative to the mover, the shading and the mover stream, from
 * BOX_RENDER_BUFFER_FIRST_MOVER */
#define BOX_DRAWS_STORE_MOVER (5)

/** Store of the mover pages of the mesh batches with a parametric surface */
#define BOX_DRAWS_STORE_MOVER_SURFACE (6)

/** Store of the mover pages of the mesh batches whose material uses MappingFrame */
#define BOX_DRAWS_STORE_MOVER_FRAME (7)

/** Store of the mover pages of the mesh batches with a parametric surface whose material uses
 * MappingFrame */
#define BOX_DRAWS_STORE_MOVER_FRAME_SURFACE (8)

/** Stores of instance pages, one per page layout */
#define BOX_DRAWS_STORES (9)

/** Streams of an instance that a change writes, a bit per stream of the instance pages */
typedef enum box_draw_kind_t {
    BOX_DRAW_TRANSFORM = 1 << BOX_RENDER_STREAM_TRANSFORM, /**< The transform stream */
    BOX_DRAW_SHADING = 1 << BOX_RENDER_STREAM_SHADING,     /**< The shading stream */
    BOX_DRAW_SURFACE = 1 << BOX_RENDER_STREAM_SURFACE,     /**< The surface stream */
    BOX_DRAW_FRAME = 1 << BOX_RENDER_STREAM_FRAME,         /**< The frame stream, which a change
                                                            *   of the transform writes too */
    BOX_DRAW_MOVER = 1 << BOX_RENDER_STREAM_MOVER,         /**< The mover stream, which a change
                                                            *   of the transform or the frame
                                                            *   writes too */
    BOX_DRAW_BOTH = BOX_DRAW_TRANSFORM | BOX_DRAW_SHADING, /**< Transform and shading */
    BOX_DRAW_ALL = BOX_DRAW_BOTH | BOX_DRAW_SURFACE | BOX_DRAW_FRAME, /**< Every stream, with the
                                                            *   mover stream they imply */
    BOX_DRAW_SLOT = 1 << 5, /**< The material slot of the shape changed, so its shading
                             *   reads its material again */
    BOX_DRAW_FADE = 1 << 6, /**< To box_draws_mark: a change that affects only the blend and
                             *   alpha test of the key (ancestor Opacity or Tint, material slot,
                             *   mover relative transform); in DrawSlot.changed: fade and tint
                             *
                             *   were computed by the walk of this extract */
    BOX_DRAW_KEY = 1 << 7   /**< A change that may change the key, which box_draws_key computes
                             *   again; without it a change keeps the key but for the blend
                             *   and the alpha test */
} box_draw_kind_t;

/** Layout of the instance pages of a store: one buffer per stream, each with its bytes per slot */
typedef struct box_draw_layout_t {
    int32_t streams;                    /**< Buffers of a page, 1 to BOX_DRAWS_STREAMS */
    uint32_t stride[BOX_DRAWS_STREAMS]; /**< Bytes of one slot in each buffer, 0 for a stream
                                         *   below streams that the pages do not have */
} box_draw_layout_t;

/** Free slots of an instance page below the end of its highest run */
typedef struct box_draw_hole_t {
    uint32_t first;         /**< First free slot */
    uint32_t count;         /**< Free slots */
} box_draw_hole_t;

/** An instance page: GPU buffers whose slots are handed out to batches as runs */
typedef struct box_draw_page_t {
    bool alive;             /**< The page is in use, else its index is free */
    uint32_t slots;         /**< Slots the page holds at most */
    uint32_t capacity;      /**< Slots its buffers hold, 0 before they are created */
    uint32_t top;           /**< End of its highest run, the slots its buffers must hold */
    int32_t runs;           /**< Runs handed out */
    ecs_vec_t holes;        /**< box_draw_hole_t below top by first slot, never adjacent */
    uint32_t serial;        /**< Bumped when the page is released, so a run of the released
                             *   page is told apart from a run of a page that reuses its index */
    uint32_t entries[BOX_DRAWS_STREAMS]; /**< Scatter entries of the frame per stream */
    uint32_t offset[BOX_DRAWS_STREAMS];  /**< Byte offset of the scatter segment of each stream
                                          *   in the change buffer */
    uint32_t written[BOX_DRAWS_STREAMS]; /**< Entries written into the segment of each stream */
} box_draw_page_t;

/** The instance pages every batch shares and the slot allocator that hands out their runs.
 *
 * Runs are handed out first fit at the lowest offset of the lowest page and merge with free
 * neighbors when freed; a run that fits no page starts a new page at the lowest free index.
 *
 * The allocator only depends on the order of its calls, so the same adds, removes and key
 * changes give the same pages and slots.
 */
typedef struct box_draw_store_t {
    box_draw_layout_t layout;   /**< Buffers of a page and their strides */
    uint32_t base;              /**< Handle of the first buffer of the first page */
    uint32_t max;               /**< Slots a page may hold at most, BOX_DRAWS_PAGE_BYTES over
                                 *   the largest stride of the layout */
    uint32_t slots;             /**< Slots a new page holds at most, up to max */
    uint32_t chunk;             /**< Instances a batch holds before a key starts another, max
                                 *   unless lowered for tests */
    ecs_vec_t pages;            /**< box_draw_page_t by page index */
    int32_t alive;              /**< Pages alive */
} box_draw_store_t;

/** Tints composed into one mix: a display encoded color becomes color * keep + add */
typedef struct box_draw_tint_t {
    float add[3];   /**< Sum of the tint colors weighted by what the later tints keep, 0..1 */
    float keep;     /**< Product of one minus the strength of every tint */
} box_draw_tint_t;

/** Batch and slot of a shape, added with every ShapeMesh */
typedef struct DrawSlot {
    int32_t batch;  /**< Index of the batch, -1 when the entity is not drawn */
    int32_t slot;   /**< Slot of the entity in the batch */
    float fade;     /**< Product of the Opacity of the ancestors, 1 without any */
    uint32_t rank;  /**< Rank of a 2D shape in the draw order of its tree (box_draw_order_t),
                     *   which lifts its depth over the elements drawn before it */
    int32_t clip;   /**< Clip index of the nearest ClipChildren ancestor of a 2D shape, 0 none */
    int32_t plane;  /**< Index of the plane record of the layer group of a 2D shape in the clip
                     *   buffer (box_draws_plane_of), 0 for none */
    int32_t slice;  /**< Index of the slice record of a sliced 2D shape in the clip buffer
                     *   (box_draws_slice_of), or of the polygon record of a polygon
                     *   (box_draws_polygon_of), 0 for none */
    bool dirty;     /**< The entity is in the list of changed entities */
    uint8_t changed; /**< box_draw_kind_t, the streams its changes since the last extract write */
    bool fitted;                /**< Whether the slot owns a fitted material */
    bool tinted;    /**< An ancestor has a Tint of a strength above 0 */
    box_draw_tint_t tint; /**< Tints of the ancestors, composed from the root down */
} DrawSlot;

/** Component id of DrawSlot */
extern ECS_COMPONENT_DECLARE(DrawSlot);

/** What a batch is keyed by */
typedef struct box_draw_key_t {
    ecs_entity_t scene;     /**< Scene root, 0 for the default scene */
    uint32_t mesh;          /**< Mesh handle */
    uint32_t pipeline;      /**< Shader handle of the pipeline */
    uint32_t depth;         /**< Shader handle of the depth prepass of a mesh, 0 for 2D shapes */
    uint8_t blend;          /**< Resolved BlendMode, Opaque unless the shape blends */
    bool clip_only;             /**< Apply geometric cuts without testing alpha */
    bool cutout;            /**< A 3D shape with AlphaCutoff, alpha tested */
    bool transmissive;      /**< A 3D shape that has or inherits Transmission or Distortion
                             *   its MeshShader has: blend is AlphaBlend, so it draws in the
                             *   sorted blended pass, cutout and shadow are false */
    bool water;             /**< A 3D shape that has or inherits Water and whose MeshShader has
                             *   water: transmissive too, drawn without a TextureBlend */
    ecs_entity_t foam;      /**< Water.foam_texture of a water shape, 0 for none */
    ecs_entity_t height;    /**< PbrTextures.height of a shape that draws with parallax, 0 for
                             *   none */
    uint8_t back_face;      /**< BackFaceMode */
    uint8_t wrap;           /**< TextureWrap of the texture samplers */
    bool dynamic_transform; /**< The shapes have DynamicTransform, owned or inherited, or are
                             *   moved by a transform transition (TransitionTransform), so the
                             *   transforms upload every frame */
    bool dynamic_material;  /**< The shapes or a ChildOf ancestor have DynamicMaterial, so the
                             *   shading uploads every frame */
    bool mover;             /**< 3D shapes that inherit DynamicTransform via DynamicTransformSpread
                             *   from an ancestor that owns it, and that no transform transition
                             *   moves: their transforms are relative to that mover.
                             *
                             *   They upload when they change and the compose pass places them with
                             *   the mover every frame. Their pages are of a mover store and
                             *   dynamic_transform is false */
    bool shadow;            /**< Instances cast shadows, false under NoShadow */
    bool fixture;           /**< The shapes or a ChildOf ancestor have LightFixture: they cast
                             *   no shadow into the tile of a light inside their world bounds.
                             *   Only set with shadow */
    ecs_entity_t owner;     /**< Sector or portal that owns the 3D shapes (box_sector_owner), 0
                             *   for the outdoors: the views that cull by portals draw them only
                             *   where they see it */
    ecs_entity_t actor;     /**< The shape or its ChildOf ancestor with PortalActor, 0 for none:
                             *   in a portal its shapes alone draw in both sectors */
    bool surface;           /**< The shapes have a parametric surface: the batch has the
                             *   surface stream, its pages are of the surface store. The mesh
                             *   already tells surfaces apart, the bit selects the store */
    bool frame;             /**< The material of the 3D shapes uses MappingFrame, or
                             *   MappingObject under a TextureFrame: the batch has the frame stream
                             *   on frame store pages; other materials never pay for it */
    bool bake;              /**< Static 3D instances without NoBake of a scene with LightBake or
                             *   ReflectionBake, drawn by the captures */
    bool carried;           /**< Opaque 3D instances without NoBake that a mover carries,
                             *   drawn by the captures of a sector grid */
    bool box_shadow;        /**< The shadows of 2D shapes (BoxShadow), drawn with the
                             *   fs_shadow entry point of the 2D shape shader */
    bool slice;             /**< Rects with an ImageSlice, drawn with the fs_slice entry point
                             *   of the 2D shape shader */
    bool polygon;           /**< Polygons (Polygon2D), drawn with the polygon variant of the 2D
                             *   shape shader */
    bool wind;              /**< 3D shapes that have or inherit a WindSway and whose
                             *   MeshShader has wind: their pipelines move the vertices
                             *   (material_wind) */
    bool skin;              /**< 3D shapes of a Skin (BOX_SKIN_SURFACE): they draw with the
                             *   pipelines of wind, which bind the clock their clips play by,
                             *   and their shadows render again every frame */
    float range[3];         /**< DrawRange near, far and fade of 3D shapes with one, own or on a
                             *   ChildOf ancestor (box_draws_range), else 0: the cull pass drops
                             *   instances out of range, the pipelines dither fades (draw_range) */
    float view_height;          /**< Orthographic height at the impostor transition */
    float range_limit;          /**< Far limit of the original draw range */
    ecs_entity_t impostor;  /**< Entity with the Impostor whose cards the batch draws, one per
                             *   instance (box_draws_card), 0 for shapes: a batch of cards is
                             *   opaque, alpha tested and draws the atlases of the impostor */
    ecs_entity_t terrain;   /**< Terrain whose tiles the batch draws, one per instance
                             *   (box_render_terrain_draws), 0 for shapes: every terrain has a
                             *   batch of its own, whose slot i is its i-th tile that draws */
    bool texture_blend;     /**< 3D shapes with a TextureBlend (texture_blend pipeline):
                             *   textures[0] is the owner of the TextureBlend, textures[2] and
                             *   textures[3] are 0, so the key does not grow */
    ecs_entity_t textures[BOX_RENDER_TEXTURE_SLOTS]; /**< Texture entities of PbrTextures */
    ecs_entity_t layers[BOX_RENDER_LAYERS]; /**< TextureLayers.layers of a 3D shape whose
                             *   shader has texture_layers and that is not transmissive, else 0:
                             *   such shapes share a batch and draw with the layers variants.
                             *
                             *   Follows textures, which the key compares with it as one block */
    uint32_t atlas;         /**< Texture handle of the glyph atlas page of a glyph batch, or 0 */
    uint32_t features;      /**< BOX_RENDER_FEATURE_* features a 3D shape draws with, 0 for 2D
                             *   shapes and texts: the lighting features of its scene and the
                             *   features of the MeshShader it matched or of the terrain shader */
    uint8_t variant_blend;  /**< BlendMode of the MeshShader a 3D shape matched */
    uint8_t request_blend;  /**< BlendMode a 3D shape asks for, which it draws with when its
                             *   MeshShader has it */
    bool request_cutout;    /**< A 3D shape asks for an alpha test, which it draws with when its
                             *   MeshShader has it */
    uint32_t planet;        /**< Planet light slot of the nearest PlanetAtmosphere at or above a
                             *   3D shape of a scene with Scene.planet_light, 0 for none */
    ecs_entity_t atmosphere; /**< Nearest PlanetAtmosphere at or above a blended 3D shape, 0 for
                             *   none: its instances that are layers around the ground of the
                             *   planet draw before the atmosphere shells (box_draws_layer) */
    bool placed;                /**< Meshes placed without instance entities. Each placed_slots
                                 *   handle refers to a slot whose entity is the prefab part */
} box_draw_key_t;

/** Batch and slot of one glyph of a Text */
typedef struct box_draw_glyph_slot_t {
    int32_t batch;  /**< Index of the batch */
    int32_t slot;   /**< Slot of the glyph in the batch */
} box_draw_glyph_slot_t;

/** Slots of the glyphs of a Text, one per glyph of its TextGlyphs, added with every Text */
typedef struct TextSlots {
    ecs_vec_t slots; /**< box_draw_glyph_slot_t */
    uint32_t rank;   /**< Rank of the glyphs in the draw order of the tree of the Text, above
                      *   the shape of its entity */
    int32_t plane;   /**< Index of the plane record of the layer group of the glyphs in the clip
                      *   buffer, 0 for none */
} TextSlots;

/** Component id of TextSlots */
extern ECS_COMPONENT_DECLARE(TextSlots);

/** Batch, slot and rank of the shadow of a 2D shape with a BoxShadow, added with every BoxShadow.
 *
 * The shadow is a second instance of the entity drawn just before its shape, in the batch of the
 * shape with the AlphaBlend blend mode, no textures and box_shadow set.
 *
 * A removed BoxShadow frees the slot and leaves the component without a batch; the changes of
 * the entity then skip it, as they check for BoxShadow. */
typedef struct BoxShadowSlot {
    int32_t batch;  /**< Index of the batch, -1 when no shadow is drawn */
    int32_t slot;   /**< Slot of the shadow in the batch */
    uint32_t rank;  /**< Rank of the shadow in the draw order of the tree of the entity, below
                     *   the shape of its entity */
    int32_t plane;  /**< Index of the plane record of the layer group of the shadow in the clip
                     *   buffer, 0 for none */
} BoxShadowSlot;

/** Component id of BoxShadowSlot */
extern ECS_COMPONENT_DECLARE(BoxShadowSlot);

/** The material components of a shape, NULL for the ones it does not have */
typedef struct box_draw_material_t {
    const Rgb *color;           /**< Base color, display encoded */
    const Opacity *opacity;     /**< Opacity of the shape itself */
    const AlphaCutoff *cutoff;  /**< Alpha test of the shape, ignored by 2D shapes */
    const PbrMaterial *pbr;     /**< Metallic and roughness */
    const Emissive *emissive;   /**< Emitted light */
    const TextureTransform *uv; /**< Scale and offset of the texture coordinates */
    const TextureMapping *mapping; /**< Source of the texture coordinates of a 3D shape, ignored
                                 *   by 2D shapes */
    const TextureFit *fit;  /**< Repeats of a round shape with a MappingFit, NULL for none */
    bool lengths;               /**< The shape has TextureLengths: a MappingObject divides its
                                 *   UVs by the mapping size */
    const TextureScroll *scroll; /**< Endless UV scrolling of a 3D shape, ignored by 2D shapes */
    double time;                /**< Total render time the scroll offsets are computed at */
    double origin[3];           /**< Render origin the
                                 *   world space patterns are packed for, 0 without one */
    const Transmission *transmission; /**< Light passing through a 3D shape */
    const ClearCoat *clear_coat; /**< Dielectric layer over a 3D shape, ignored by 2D shapes */
    const SpecularAnisotropy *anisotropy; /**< Stretched highlight of a 3D shape, ignored by 2D
                                 *   shapes */
    const Sheen *sheen;         /**< Grazing rim of a 3D shape, ignored by 2D shapes */
    const DiffuseTransmission *diffuse_transmission; /**< Back lit glow of a 3D shape, ignored
                                 *   by 2D shapes */
    const Fresnel *fresnel;     /**< Artistic rim of a 3D shape, ignored by 2D shapes */
    const Distortion *distortion; /**< Shimmer of the scene behind a 3D shape, ignored by 2D
                                 *   shapes and by Water */
    const Water *water;         /**< Water surface of a 3D shape, ignored by 2D shapes */
    const WaterWaves *waves;    /**< Travelling waves of the Water, NULL without Water */
    const WaterFlow *flow;      /**< Velocity the waves, caustics and, with its textures, the
                                 *   normal map and foam texture move with, NULL without Water */
    uint32_t water_waves;       /**< Set of the waves in the wave table, 0 for none */
    const WaterCaustics *caustics; /**< Caustics of the Water, NULL without Water */
    const WaterSpectrum *spectrum; /**< Spectrum waves of the Water, whose slopes its fragments
                                 *   take from the view, NULL without Water */
    float caustics_frame[2];    /**< Offset of the water frame of the caustics in cells, wrapped
                                 *   (box_draws_water_caustics_frame), 0 for still water */
    const WindSway *sway;       /**< Wind sway of a 3D shape, ignored by 2D shapes */
    double wind_clock;          /**< Wind clock the phases of the sway are packed for, read
                                 *   with sway */
    const VertexReveal *reveal; /**< Hides the parts of a 3D mesh by its per vertex data, ignored
                                 *   by 2D shapes */
    const ParallaxOcclusion *parallax; /**< Parallax mapping of a 3D shape, ignored in 2D */
    const VertexOcclusion *occlusion; /**< Occludes the indirect light of a 3D mesh by its per
                                 *   vertex data, ignored by 2D shapes */
    const Tint *tint;           /**< Tint of the shape itself, applied after the inherited */
    const box_draw_tint_t *inherited; /**< Composed tints of the ancestors, NULL for none */
    const Shape2D *shape2d;     /**< Resolved 2D shape, NULL for a 3D shape */
    const Border *border;       /**< Border shape2d was resolved with, NULL for none, read by
                                 *   the target of a transition */
    bool border_radius;         /**< The corner radius of shape2d is the Border.radius: the
                                 *   shape is a Rect */
    float fade;                 /**< Product of the Opacity of the ancestors */
    int32_t clip;               /**< Clip index of a 2D shape or glyph, 0 for none */
    int32_t slice;              /**< Slice record index of a sliced 2D shape, polygon record
                                 *   index of a polygon, 0 for none */
    uint32_t rank;              /**< Rank of a 2D shape or glyph in the draw order of its tree */
    int32_t plane;              /**< Plane record index of the layer group of a 2D shape or
                                 *   glyph, 0 for none */
} box_draw_material_t;

/** What the record a material transition patches is */
typedef enum box_draw_transition_kind_t {
    BOX_DRAW_TRANSITION_TABLE = 0,  /**< A box_render_material_t of the material table */
    BOX_DRAW_TRANSITION_SHAPE,      /**< The box_render_shading_t of a 2D shape */
    BOX_DRAW_TRANSITION_GLYPH,      /**< The box_render_shading_t of a glyph */
    BOX_DRAW_TRANSITION_MESH,       /**< The box_render_mesh_shading_t of a mesh shape: its tint
                                     *   and alpha */
    BOX_DRAW_TRANSITION_BOX_SHADOW  /**< The box_render_shading_t of the shadow of a 2D shape:
                                     *   its color and cover alpha (material.w), or all of it
                                     *   and its transform for a box shadow record */
} box_draw_transition_kind_t;

/** The target material of a record a material transition patches, as the game thread encoded
 * the record from it, in the packet data of a material or shading record.
 *
 * The resolver replaces the value of each component that has a node by the value the node
 * renders and encodes the record again with the functions the game thread used, so a component
 * at its target gives the bytes of the record without a transition. */
typedef struct box_draw_transition_material_t {
    uint32_t nodes[BOX_RENDER_TRANSITION_COMPONENTS]; /**< By component, the node that owns the
                             *   value and runs a transition of it, 0 to keep the target */
    uint32_t present;       /**< 1 << box_render_transition_component_t per component the
                             *   material has */
    uint8_t kind;           /**< box_draw_transition_kind_t */
    bool tinted;            /**< inherited holds the tints of the ancestors */
    Rgb color;              /**< Rgb */
    AlphaCutoff cutoff;     /**< AlphaCutoff */
    PbrMaterial pbr;        /**< PbrMaterial */
    Emissive emissive;      /**< Emissive */
    TextureTransform uv;    /**< TextureTransform */
    TextureMapping mapping; /**< TextureMapping, which has no transition: the record keeps it */
    bool mapped;            /**< The material has a TextureMapping */
    TextureScroll scroll;   /**< TextureScroll, which has no transition: the record keeps it */
    bool scrolled;          /**< The material has a TextureScroll */
    double time;            /**< Total render time the scroll offsets are computed at */
    double origin[3];       /**< Render origin the world space
                             *   patterns are packed for */
    Transmission transmission; /**< Transmission */
    ClearCoat clear_coat;   /**< ClearCoat */
    SpecularAnisotropy anisotropy; /**< SpecularAnisotropy */
    Sheen sheen;            /**< Sheen */
    DiffuseTransmission diffuse_transmission; /**< DiffuseTransmission */
    Fresnel fresnel;        /**< Fresnel */
    Distortion distortion;  /**< Distortion */
    Water water;            /**< Water, which has no transition: the record keeps it */
    bool watered;           /**< The material has a Water */
    uint32_t water_waves;   /**< Set of the WaterWaves of the Water in the wave table, which
                             *   has no transition: the record keeps it */
    WaterCaustics caustics; /**< WaterCaustics, which has no transition: the record keeps it */
    bool flowed;            /**< The Water has a WaterFlow */
    WaterFlow flow;         /**< Its WaterFlow, read with flowed */
    bool causticked;        /**< The Water has a WaterCaustics */
    float caustics_frame[2]; /**< Offset of the water frame of the caustics in cells */
    WindSway sway;          /**< WindSway, which has no transition: the record keeps it */
    bool swayed;            /**< The material has a WindSway */
    VertexReveal reveal;    /**< VertexReveal, which has no transition: the record keeps it */
    bool revealed;          /**< The material has a VertexReveal */
    VertexOcclusion occlusion; /**< VertexOcclusion, which has no transition: the record keeps
                             *   it */
    bool occluded;          /**< The material has a VertexOcclusion */
    double wind_clock;      /**< Wind clock the phases of the sway were packed for */
    Opacity opacity;        /**< Opacity of the shape itself */
    Tint tint;              /**< Tint of the shape itself */
    box_draw_tint_t inherited; /**< Tints of the ancestors, when tinted */
    float fade;             /**< Product of the Opacity of the ancestors */
    Shape2D shape2d;        /**< The 2D shape of a shape record, of a box shadow record, with
                             *   its target Border */
    Border border;          /**< Border of the 2D shape of a shape or box shadow record, which
                             *   the encode applies to shape2d (box_shape2d_border) */
    bool border_radius;     /**< The corner radius of shape2d is the Border.radius: a Rect */
    uint32_t fade_node;     /**< Nearest node at or above the entity with an active Tint or
                             *   Opacity transition, 0 for none: the resolver replaces
                             *   inherited and fade by the values it renders */
    bool fade_self;         /**< The entity is that node: it inherits what the node renders
                             *   above it, and its own Tint and Opacity are values of the node */
    box_draw_tint_t fade_rel; /**< Composed tints of the entities strictly between the node and
                             *   the entity, applied after those of the node */
    float fade_alpha;       /**< Product of the opacities of those entities */
    float opacity_scale;    /**< Factor of the own Opacity, the alpha of the span of a glyph */
    rgba shadow;            /**< Display encoded color of a BoxShadow, of a shadow record */
    float shadow_cover;     /**< The alpha the shape of a shadow record covers it with at an
                             *   opacity of 1, 0 for a blend mode that covers nothing */
    uint8_t shadow_blend;   /**< Blend mode of the batch of the shape of a shadow record, from
                             *   which shadow_cover is computed again for a rendered Border */
} box_draw_transition_material_t;

/** What a box shadow record points at in the packet data: the target of the shadow of a 2D
 * shape whose BoxShadow transitions, which the resolver resolves again with the BoxShadow its
 * node renders (box_draws_box_shadow_patch).
 *
 * The shadow box shapes both the instance matrix and most words of the shading, so the record
 * writes the whole transform and shading of the shadow slot. */
typedef struct box_draw_transition_box_shadow_t {
    box_draw_transition_material_t material; /**< Kind BOX_DRAW_TRANSITION_BOX_SHADOW: the
                             *   tints, opacity and fade of the shape with their nodes, the cover
                             *   alpha of the shape and in shape2d the resolved Rect */
    BoxShadow shadow;       /**< Target BoxShadow */
    float mesh_scale[2];    /**< ShapeMesh.scale of the shape, x and y, when meshed */
    bool meshed;            /**< The shape has a ShapeMesh */
    float world[4][4];      /**< Column major: target world matrix of the shape relative to the
                             *   render origin */
    float rel[4][4];        /**< Column major: the target chain from the node that moves the
                             *   shape (the parent of the record) down to the shape, read when
                             *   that node has a pose in the packet */
    uint32_t transform;     /**< Packet data offset of the box_render_transform_t of the shadow */
} box_draw_transition_box_shadow_t;

/** A matrix known to lie, element by element, between two matrices: the world matrices a node
 * of a transform transition can render with in a frame */
typedef struct box_draw_transition_range_t {
    mat4 lo;                    /**< Minimum of each element */
    mat4 hi;                    /**< Maximum of each element */
} box_draw_transition_range_t;

/** A blended instance of a view, ordered back to front by its view depth */
typedef struct box_draw_sorted_t {
    float depth;            /**< View space z of the instance origin, of the farthest point of a
                             *   Water, smaller is farther */
    bool atmosphere;        /**< The instance is a layer around the ground of a planet
                             *   (box_draws_layer) */
    int32_t batch;          /**< Index of the batch */
    int32_t slot;           /**< Slot of the instance in the batch */
} box_draw_sorted_t;

/** What the draw order knows of an entity or an ancestor of one, from one walk up its
 * hierarchy */
typedef struct box_draw_order_node_t {
    uint32_t first;         /**< Offset of its path in the keys of the order */
    int32_t depth;          /**< Keys in its path */
    uint32_t z;             /**< Its z key, which a changed Position z is compared with */
    bool floating;          /**< It or an ancestor floats (LayoutFloat without clip) */
    ecs_entity_t tree;      /**< Topmost of it and its ancestors that is not a scene root, 0
                             *   when every one is */
} box_draw_order_node_t;

/** An entity with 2D slots in the draw order */
typedef struct box_draw_order_t {
    ecs_entity_t entity;    /**< The entity, its shape slot first and then its glyph slots */
    const uint64_t *path;   /**< Sibling keys of the entity and its ancestors, root first */
    int32_t depth;          /**< Keys in path */
    bool floating;          /**< The entity or an ancestor floats, so it draws after the rest */
    ecs_entity_t tree;      /**< Topmost ancestor that is not a scene root, the entity itself
                             *   without one: the entities of a tree count their ranks together */
    ecs_entity_t anchor;    /**< Topmost 2D shape among it and its ancestors as of the last runs,
                             *   0 for none */
} box_draw_order_t;

/** Consecutive slots of one batch that draw one after another in the draw order of a scene */
typedef struct box_draw_run_t {
    ecs_entity_t scene;     /**< Scene root, 0 for the default scene */
    int32_t batch;          /**< Index of the batch */
    uint32_t first;         /**< First slot */
    uint32_t count;         /**< Slots of the run */
} box_draw_run_t;

/** A parent with OrderedChildren whose child order the draw order was computed from */
typedef struct box_draw_parent_t {
    ecs_entity_t parent;    /**< The parent */
    int32_t first;          /**< First of its children in the copied children */
    int32_t count;          /**< Children it had */
} box_draw_parent_t;

/** Texture frame of the frame record of a slot of a frame batch */
typedef struct box_draw_frame_src_t {
    ecs_entity_t frame;     /**< Nearest TextureFrame at or above the shape, 0 for none */
    uint8_t mode;           /**< TextureMappingMode of the shape */
    bool live;              /**< The record of a slot of a mover batch is written every frame: a
                             *   MappingFrame shape whose frame does not move with its mover */
} box_draw_frame_src_t;

/** Bounds of the slots of a mover batch that move with one mover, in the frame of the mover */
typedef struct box_draw_group_t {
    uint32_t mover;         /**< Index of the mover */
    float min[3];           /**< Minimum corner of the boxes of the slots */
    float max[3];           /**< Maximum corner of the boxes of the slots */
    float extent[3];        /**< Largest half size of the box of a slot on each axis */
} box_draw_group_t;

/** The draw state of a mover of the mover registry (box_transform_movers_t), an entity that
 * owns DynamicTransform, which places the shapes of the mover batches that move with it */
typedef struct box_draw_mover_t {
    int32_t refs;           /**< Slots that move with it, 0 for an index without slots */
    box_render_transform_t pose; /**< Its world transform when the movers were last placed */
    box_render_transform_t was; /**< Its world transform before that */
    float scale;            /**< Its uniform world scale when its slots were last written */
    int32_t group;          /**< Index of its group in the last batch box_draws_groups made the
                             *   groups of, valid while that group is of this mover */
    bool moved;             /**< pose differs from was */
} box_draw_mover_t;

/** The world transform of a texture frame and its inverse, computed once per extract */
typedef struct box_draw_frame_pose_t {
    ecs_entity_t frame;     /**< The texture frame */
    int64_t tick;           /**< Extract it was computed in */
    bool valid;             /**< The frame has a world transform that inverts */
    dvec3 position;         /**< World position of the frame, the origin of inv */
    mat4 inv;               /**< Inverse of its world transform relative to its position */
    float scale;            /**< Its uniform world scale */
} box_draw_frame_pose_t;

/** What makes a binding of the batches: the handles of their textures, foam and wrap, and the
 * entities their TextureBlend and TextureLayers are packed from. Zeroed before it is filled, so
 * it compares as bytes */
typedef struct box_draw_binding_key_t {
    uint32_t textures[BOX_RENDER_TEXTURE_SLOTS]; /**< Texture handles of the layers */
    uint32_t foam;          /**< Texture handle of the foam texture of a water batch */
    uint32_t height;        /**< Texture handle of the height map of a parallax batch */
    uint32_t wrap;          /**< TextureWrap of the sampler */
    uint32_t mesh;          /**< Mesh of a TextureBlend batch, the grid mesh of a Terrain with
                             *   masks, else 0 */
    uint32_t layered;       /**< 1 for a batch that binds a layers group, also a terrain batch
                             *   without TextureLayers whose terrain shader has texture_layers */
    ecs_entity_t blend;     /**< Owner of the TextureBlend, 0 for none */
    ecs_entity_t layers[BOX_RENDER_LAYERS]; /**< Entities of the TextureLayers, all 0 for none */
} box_draw_binding_key_t;

/** A BOX_RENDER_BINDING the batches hold: one per distinct key, which the backend keeps the bind
 * groups of. Its TextureBlend and TextureLayers are packed once per extract that draws with it,
 * and sent again when they changed */
typedef struct box_draw_binding_t {
    box_draw_binding_key_t key; /**< What it is made of */
    box_render_binding_t desc; /**< What it binds, as last sent */
    int64_t packed;         /**< Extract (box_render_draws_t.tick) that last packed it */
    int32_t refs;           /**< Batches holding it, 0 while it is free */
    uint32_t next;          /**< Handle of the next binding with the same hash, 0 for none */
    bool sent;              /**< The backend of the packet generation has it */
} box_draw_binding_t;

/** What the record of an opaque mesh batch is made from besides its key, which the record of the
 * extract before is sent again for while it holds */
typedef struct box_draw_record_stamp_t {
    uint64_t globals;       /**< box_render_draws_t.record_globals */
    uint32_t instances;     /**< Handle of the transform stream of its page */
    uint32_t first;         /**< First slot of its run */
    uint32_t count;         /**< Instances */
    float lod_pixels;           /**< Projected size used for detail selection */
    float lod_radius;           /**< Shared radius for projecting the batch */
    uint32_t lods[BOX_LOD_LEVELS_MAX]; /**< Mesh of each level of detail */
    uint32_t atlas[3];      /**< Albedo, depth and normal atlas of its impostor */
    float center[3];        /**< Center of the local bounds when bounded */
    float extent[3];        /**< Extent of the local bounds when bounded */
    float min[3];           /**< Minimum corner of the world bounds */
    float max[3];           /**< Maximum corner of the world bounds */
    float radius;           /**< Radius of the world bounds */
    float wind_reach;       /**< Reach of its wind */
    uint32_t flags;         /**< Bounded, world bounds valid, kept record valid */
} box_draw_record_stamp_t;

/** A batch: the entities of its slots, their instance data and what the GPU still needs */
typedef struct box_draw_batch_t {
    box_draw_key_t key;     /**< Key of the batch */
    uint64_t caster_hash;       /**< Hash of geometry and state affecting shadow casters */
    bool alive;             /**< The batch is in use, else it is on the free list */
    int32_t next;           /**< Next batch with the same hash, -1 for none */
    int32_t page;           /**< Instance page of its run, -1 before it has one */
    uint32_t first;         /**< First slot of its run in the page */
    uint32_t capacity;      /**< Slots of its run */
    uint8_t full;           /**< box_draw_kind_t, streams that upload every instance instead of
                             *   the changed slots */
    uint32_t sent;          /**< Slots of its run the GPU holds the instances of: the instances
                             *   it had when it was last sent, 0 before */
    uint64_t uploaded[BOX_DRAWS_STREAMS]; /**< Hash of each stream that uploads every frame as
                             *   it was last sent, which tells the redraw whether it changed */
    int32_t from_page;      /**< Page of the run it moved out of in this extract */
    uint32_t from_first;    /**< First slot of that run */
    uint32_t from_count;    /**< Slots of that run whose instances the GPU copies into the new
                             *   run instead of uploading them, 0 when it did not move */
    uint32_t from_serial;   /**< Serial of that page when the batch moved, see
                             *   box_draw_page_t */
    bool ready;             /**< The backend has the mesh and the instances this frame */
    bool unseen;            /**< 2D shapes no view of the frame sees the owner of: neither placed
                             *   nor sent until one does (box_draws_sight) */
    uint32_t binding;       /**< Handle of the binding it holds, 0 for none */
    bool was_ready;         /**< It had them in the last frame, so a caster batch that gets
                             *   them records the regions of its slots */
    uint32_t shadow_texture; /**< Revision of the albedo image an alpha tested caster batch had
                             *   in the last frame, see box_textures_revision */
    bool bounds_dirty;      /**< The surface of a slot changed since the bounds were computed */
    bool bounded;           /**< A slot holds a parametric surface, see center and extent */
    float center[3];        /**< Center of the local bounds of every slot, when bounded */
    float extent[3];        /**< Half size of the local bounds of every slot, when bounded */
    bool world_dirty;       /**< A slot, its transform or its surface changed since the world
                             *   bounds were computed */
    bool world_valid;       /**< world_min, world_max and world_radius hold the world bounds */
    float local[6];         /**< Local center and extent every slot is bounded with, computed
                             *   once per send (box_draws_batch_local) */
    bool local_valid;       /**< local holds the bounds of the surfaces or of the mesh */
    bool local_mesh;        /**< local holds the bounds of the mesh, which do not change */
    float world_min[3];     /**< Minimum corner of the world bounds of its slots, padded */
    float world_max[3];     /**< Maximum corner of the world bounds of its slots, padded */
    float world_radius;     /**< Largest radius of the world box of a slot, padded */
    float world_wind;       /**< wind_reach the world bounds were grown by */
    float wind_reach;       /**< Largest world distance the WindSway of a slot of a wind batch
                             *   moves a vertex in the wind of this extract (box_draws_wind) */
    bool reach_dirty;       /**< A slot was added or removed since wind_reach was computed */
    bool reach_valid;       /**< wind_reach was computed for reach_speed, reach_gust, reach_size
                             *   and reach_sways */
    float reach_speed;      /**< Wind speed wind_reach was computed for */
    float reach_gust;       /**< Wind gust wind_reach was computed for */
    float reach_size;       /**< Size of the slots wind_reach was computed for */
    uint32_t reach_sways;   /**< box_render_draws_t.sways when wind_reach was computed */
    bool wind_box_dirty;    /**< A slot or its transform changed since wind_min and wind_max
                             *   were computed */
    bool nearest_dirty;     /**< A slot or its transform changed since nearest was ordered */
    float nearest_at[2];    /**< World X and Z of the camera nearest was ordered for */
    ecs_vec_t nearest;      /**< uint32_t, the slots of a batch of terrain tiles ordered by
                             *   their distance to the camera (box_draws_send_nearest), empty
                             *   before they were ordered */
    bool wind_boxed;        /**< wind_min and wind_max hold the box around the slots */
    float wind_local[6];    /**< Local center and extent wind_min and wind_max were computed
                             *   with */
    float wind_min[3];      /**< Minimum corner of the box around the world box of every slot of
                             *   a wind caster batch, before its reach (box_draws_wind) */
    float wind_max[3];      /**< Maximum corner of that box */
    float lod_pixels;           /**< Projected size used for detail selection */
    float lod_radius;           /**< Common radius of uniformly scaled instances */
    uint32_t lods[BOX_LOD_LEVELS_MAX]; /**< Mesh of each level of detail the views of the packet
                             *   use, see box_render_batch_t.lods */
    int64_t record_frame;   /**< Frame of the packet its batch record was last sent in */
    int32_t record;         /**< Index of that record in the batches of the packet */
    box_render_batch_t kept; /**< The record of an opaque mesh batch the last extract made,
                             *   sent again while stamp holds */
    box_draw_record_stamp_t stamp; /**< What kept was made from, flags 0 for none */
    int64_t transform_frame; /**< Frame of the packet the transform stream of its run was last
                             *   uploaded in */
    uint32_t transform_data; /**< Offset of that upload in the packet data, where the transform
                             *   of slot i starts at i * sizeof(box_render_transform_t) */
    int64_t shading_frame;  /**< Frame of the packet the shading stream of its run was last
                             *   uploaded in */
    uint32_t shading_data;  /**< Offset of that upload in the packet data, where the shading of
                             *   slot i of a 2D batch starts at i * sizeof(box_render_shading_t) */
    ecs_vec_t entities;     /**< ecs_entity_t per slot */
    ecs_vec_t glyphs;       /**< int32_t per slot of a glyph batch, the glyph of its Text */
    ecs_vec_t placed;       /**< int32_t per slot of a placed batch, its handle in
                             *   box_render_draws_t.placed_slots */
    ecs_vec_t streams[BOX_DRAWS_STREAMS]; /**< The instance data of each stream of the layout of
                             *   its store, an element of the stride of the stream per slot, empty
                             *   for a stream the layout does not have.
                             *
                             *   BOX_RENDER_STREAM_TRANSFORM box_render_transform_t, relative to the
                             *   mover of a mover batch; BOX_RENDER_STREAM_SHADING
                             *   box_render_shading_t (2D) or box_render_mesh_shading_t (mesh).
                             *
                             *   BOX_RENDER_STREAM_SURFACE box_render_surface_t;
                             *   BOX_RENDER_STREAM_FRAME box_render_transform_t relative to the
                             *   texture frame; BOX_RENDER_STREAM_MOVER uint32_t mover record */
    ecs_vec_t frame_srcs;   /**< box_draw_frame_src_t per slot of a frame batch, the texture frame
                             *   its frame record was written from */
    int32_t live_frames;    /**< Slots of a mover frame batch whose frame record is written every
                             *   frame (box_draw_frame_src_t.live) */
    ecs_vec_t groups;       /**< box_draw_group_t, the bounds of the slots of a mover batch in
                             *   the frame of each of its movers */
    bool groups_dirty;      /**< A slot, its transform or its surface changed since the groups
                             *   were made */
    ecs_vec_t changed[BOX_DRAWS_STREAMS]; /**< int32_t per stream, slots whose data of a stream
                             *   that does not upload every frame the GPU does not have */
} box_draw_batch_t;

/** The slice record of a sliced 2D shape (box_draws_slice_of): two consecutive records of the
 * clip buffer that hold its box_render_slice_t, which are 0 in the entities of the clips.
 *
 * The record is computed again in a send when the shape changed since, or when the Texture of
 * its image got another size, such as when it finished loading.
 */
typedef struct box_draw_slice_t {
    ecs_entity_t entity;    /**< The shape, 0 for a free entry */
    ecs_entity_t texture;   /**< Texture entity of its Image when the record was computed */
    int32_t index;          /**< First of the two clip indices of its record */
    int32_t width;          /**< Texture size the record was computed with, 0 without one */
    int32_t height;         /**< Texture height the record was computed with */
    bool dirty;             /**< The shape changed since the record was computed */
    bool polled;            /**< The texture has no Texture, as the image of a Surface, so its
                             *   size is checked every send */
} box_draw_slice_t;

/** The polygon record of a Polygon2D (box_draws_polygon_of): consecutive records of the clip
 * buffer that hold its box_render_polygon_t and its edges, which are 0 in the entities of the
 * clips. The record is computed again in a send when the shape changed since.
 */
typedef struct box_draw_polygon_t {
    ecs_entity_t entity;    /**< The shape, 0 for a free entry */
    int32_t index;          /**< First clip index of its record */
    int32_t count;          /**< Clip records the entry holds */
    bool dirty;             /**< The shape changed since the record was computed */
} box_draw_polygon_t;

/** A run of free clip records of the polygon records, reused by a polygon that fits it */
typedef struct box_draw_polygon_run_t {
    int32_t index;          /**< First clip index */
    int32_t count;          /**< Clip records */
} box_draw_polygon_run_t;

/** The ClipChildren elements the 2D draws clip to, by clip index.
 *
 * An element gets an index when a 2D draw below it first asks for it and keeps it until it loses
 * ClipChildren, so the instances that hold the index stay valid; freed indices are reused. Index
 * 0 is no clip. The areas are computed every frame and uploaded when one changed.
 */
typedef struct box_draw_clips_t {
    ecs_map_t index;        /**< Element to its clip index */
    ecs_map_t floats;       /**< Float with LayoutFloat.hide_clipped to its clip index, whose
                             *   area is empty while its anchor is clipped out; freed in a send
                             *   once the float is gone or no longer hides */
    ecs_map_t planes;       /**< Anchor of a layer group to the clip index of its plane record
                             *   (box_draws_plane_of); freed when the order no longer has the
                             *   group or the anchor is gone */
    ecs_vec_t entities;     /**< ecs_entity_t per clip index, 0 for a free index */
    ecs_vec_t records;      /**< box_render_clip_t per clip index, as the backend has them */
    ecs_vec_t stale;        /**< bool per clip index: the record of its ClipChildren element is
                             *   computed again in the next send */
    ecs_vec_t free;         /**< int32_t, clip indices to reuse */
    ecs_map_t slices;       /**< Sliced 2D shape to its entry in slice_entries */
    ecs_vec_t slice_entries; /**< box_draw_slice_t, the slice records */
    ecs_vec_t slice_free;   /**< int32_t, entries of slice_entries to reuse with their records */
    ecs_map_t polygons;     /**< Polygon to its entry in polygon_entries */
    ecs_vec_t polygon_entries; /**< box_draw_polygon_t, the polygon records */
    ecs_vec_t polygon_free; /**< box_draw_polygon_run_t, records of freed polygon entries */
    uint32_t capacity;      /**< Clips the clip buffer holds, 0 before it is created */
    int32_t tagged;         /**< Entities with ClipChildren, so a world without any skips the
                             *   walk up the hierarchy */
    int32_t changed_first;  /**< First record of the polygon records that changed since the
                             *   last upload, uploaded alone when no other record changed */
    int32_t changed_end;    /**< End of the changed polygon records, changed_first for none */
    double origin[3];       /**< Render origin the clip records were computed for */
    bool dirty;             /**< A record changed since the last upload */
    bool all_stale;         /**< Every clip record is computed again in the next send: the
                             *   hierarchy, a ClipChildren or a LayoutFloat changed */
    bool slices_stale;      /**< A Texture changed, so the slice records check its size */
    bool slices_dirty;      /**< A slice entry is dirty */
} box_draw_clips_t;

/** Consecutive records of the material table one send uploaded */
typedef struct box_draw_material_upload_t {
    uint32_t first;         /**< First slot */
    uint32_t count;         /**< Slots */
    uint32_t data;          /**< Offset of the records in the packet data */
} box_draw_material_upload_t;

/** A slot of the material table: shared by the owners whose material packs to its record, or
 * private to one owner */
typedef struct box_draw_material_slot_t {
    ecs_entity_t owner;     /**< Owner of a private slot, 0 for a shared or free slot */
    uint64_t hash;          /**< Hash of the record of a shared slot */
    int32_t refs;           /**< Owners of a shared slot, slot 0 one more; 0 for a private or
                             *   free slot */
    int32_t stamp;          /**< box_draw_materials_t.stamp when the walk of a running material
                             *   transition last took the private slot */
    uint8_t flags;          /**< Lists the slot is in and why it is private (materials.c) */
} box_draw_material_slot_t;

/** The phases of the WaterWaves of an owner of the material table, a set of the wave table */
typedef struct box_draw_water_waves_state_t {
    ecs_entity_t owner;     /**< Owner of the slot whose Water has the waves, 0 for a free set */
    double time;            /**< Total render time the phases were integrated to */
    double phases[4];       /**< Phase of each wave, wrapped to 0..2 pi
                             *   (box_draws_water_waves_step) */
} box_draw_water_waves_state_t;

/** The water frame of the WaterCaustics of an owner of the material table that has a
 * WaterFlow */
typedef struct box_draw_water_caustics_state_t {
    double time;            /**< Total render time the frame was integrated to */
    double frame[2];        /**< Offset of the water frame in cells, the integral of the WaterFlow
                             *   velocity over the scale, wrapped to 0..BOX_RENDER_CAUSTICS_PERIOD
                             *   (box_draws_water_caustics_step) */
    double rate[2];         /**< Cells per second the frame moves since time: the WaterFlow
                             *   velocity over the scale its record was last packed with */
    double base[2];         /**< The frame at the epoch of the table as its record holds it, which
                             *   the shader moves on by the rate */
} box_draw_water_caustics_state_t;

/** The wave table (BOX_RENDER_BUFFER_WATER_WAVES) as the main thread integrates and packs it */
typedef struct box_draw_water_waves_t {
    box_draw_water_waves_state_t states[BOX_RENDER_WATER_WAVE_SETS]; /**< By set, set 0
                             *   unused */
    box_render_water_waves_t table[BOX_RENDER_WATER_WAVE_SETS]; /**< By set, as uploaded */
    uint32_t used;          /**< Sets up to the highest one ever handed out plus one, which the
                             *   send uploads */
    bool created;           /**< The table buffer was created */
    bool dirty;             /**< A set changed since the last upload */
    bool full;              /**< A Water found no free set, which was logged */
} box_draw_water_waves_t;

/** The material table, slot 0 the default material, as the main thread packed it and what the
 * GPU still needs of it.
 *
 * Mesh shapes that own material components share a slot per distinct record, with reference
 * counts. Prefabs, shapes of DynamicMaterial batches, with a TextureScroll (packed every send)
 * or a running material transition own a private slot, packed from its owner, patched by slot.
 *
 * Slots are handed out from the free list, last freed first, else after the highest slot, so
 * the same adds and removes give the same slots.
 */
typedef struct box_draw_materials_t {
    ecs_vec_t records;      /**< box_render_material_t per slot, as packed last */
    ecs_vec_t slots;        /**< box_draw_material_slot_t per slot */
    ecs_vec_t dirty;        /**< uint32_t, slots the next send packs and uploads */
    ecs_vec_t free;         /**< uint32_t, freed slots */
    ecs_map_t owned;        /**< Owner entity to its slot, with a pending bit above the low 32
                             *   bits while the owner of a shared slot waits to be hashed */
    ecs_map_t origin_owners; /**< Owners whose water or wind records use the render origin */
    ecs_map_t contents;     /**< Hash of a record to the shared slot that holds it */
    ecs_vec_t pending;      /**< ecs_entity_t, owners of shared slots whose material changed */
    ecs_vec_t transiting;   /**< uint32_t, private slots of running material transitions */
    ecs_vec_t scrolling;    /**< uint32_t, private slots whose owner has a TextureScroll, packed
                             *   again every send */
    double time;            /**< Total render time of the packet the table packs for, which
                             *   moves the TextureScroll offsets */
    int32_t stamp;          /**< Extracts the table resolved, which dates the transitions */
    uint32_t capacity;      /**< Records the table buffer holds, 0 before it is created */
    int32_t alive;          /**< Slots alive, slot 0 included */
    bool overflow;          /**< An id past what the binding holds was logged */
    int64_t uploaded_frame; /**< Frame of the packet of the last send that uploaded */
    ecs_vec_t uploaded;     /**< box_draw_material_upload_t of that send */
    float transmission_roughness; /**< Largest roughness of the transmissive materials, 1 for a
                             *   diffuse blur, 0 without any */
    bool features_valid;    /**< transmission_roughness was computed from the records */
    box_draw_water_waves_t *waves; /**< The wave table, NULL until a Water has WaterWaves */
    ecs_map_t caustics;     /**< Owner whose Water has WaterCaustics and a WaterFlow to its
                             *   box_draw_water_caustics_state_t, allocated */
    double origin[3];       /**< Render origin the records were packed for */
    double epoch;           /**< Total render time the words of the records that change with
                             *   the time are packed for; the shader moves them on by the clock
                             *   of the frame (box_render_material_clock_t) */
    double clock_epoch;     /**< WindStatus.clock at the epoch */
    bool epoch_valid;       /**< A send set the epoch */
    box_render_material_clock_t clock; /**< Clock record 0 holds on the GPU, valid with
                             *   clock_sent */
    bool clock_sent;        /**< The buffer holds clock: no upload of record 0 replaced it */
    ecs_vec_t cut_data;         /**< Packed cutout vectors sent to the backend */
    int32_t cut_base;           /**< Offset of the cutout table in material storage */
    uint64_t cut_revision;      /**< Last uploaded revision of the cutout table */
} box_draw_materials_t;

/** The root of a changed subtree and the streams the change writes for each of its entities */
typedef struct box_draw_moved_t {
    ecs_entity_t root;      /**< Root of the subtree */
    uint8_t kinds;          /**< box_draw_kind_t */
} box_draw_moved_t;

/** An ancestor with an Opacity or a Tint, in a chain from the nearest ancestor up, which a
 * subtree walk carries down so a shape composes the fade of its ancestors without an up search */
typedef struct box_draw_fade_link_t {
    Opacity opacity;        /**< Its Opacity, when has_opacity */
    Tint tint;              /**< Its Tint, when has_tint */
    bool has_opacity;       /**< It has an Opacity */
    bool has_tint;          /**< It has a Tint */
    int32_t next;           /**< Index of the next ancestor of the chain, -1 for none */
} box_draw_fade_link_t;

/** An entity of a subtree walk with the chain of its ancestors */
typedef struct box_draw_walk_t {
    ecs_entity_t e;         /**< The entity */
    int32_t fade;           /**< Index of the first box_draw_fade_link_t of its ancestors, -1 for
                             *   none */
} box_draw_walk_t;

/** Value of a mesh in box_render_draws_t.meshes whose edge adjacency the backend received */
#define BOX_DRAWS_MESH_EDGES (2)

/** Geometry and material cached for one part of a placed prefab */
typedef struct box_draw_placed_part_t {
    box_draw_key_t key;         /**< Batch key of the part */
    ShapeMesh shape;            /**< Mesh handle and scale of the shape */
    box_render_mesh_shading_t shading; /**< Packed shading of the part */
    box_render_surface_t surface; /**< Packed surface and bounds when the batch uses a surface */
    uint64_t hash;              /**< Hash of the reusable draw data */
    bool fitted;                /**< Whether the material needs fitting to each transform */
    bool drawn;                 /**< Whether the part contributes a draw */
} box_draw_placed_part_t;

/** The slots of a tile of an area */
typedef struct box_draw_placed_tile_t {
    ecs_entity_t tint_area;     /**< Area supplying the inherited tint */
    double frame[3];            /**< Origin of the last placement records */
    ecs_vec_t records;          /**< Packed records retained for comparison */
    ecs_entity_t area;         /**< The pcg.Area entity */
    uint64_t tile;             /**< Key of the tile */
    uint64_t generation;       /**< Generation of the records the slots were written for */
    uint64_t shown_revision;   /**< Revision of the records that draw the slots are of */
    uint64_t looks;            /**< Hash of the looks the slots were written with */
    ecs_vec_t parts;           /**< Hash of the keys and shading of the parts and cards the
                                *   slots were written with */
    uint64_t found;            /**< placed_revision of the draws parts was hashed at */
    int64_t tick;              /**< Update the tile was last in the rings in */
    ecs_vec_t first;           /**< int32_t per record, its first handle in handles, -1 when
                                *   it does not draw */
    ecs_vec_t handles;         /**< int32_t, handles of the slots of the parts of the records */
} box_draw_placed_tile_t;

/** Main thread state of the instanced batches */
typedef struct box_render_draws_t {
    ecs_query_t *dynamic_transform; /**< Shapes with DynamicTransform */
    ecs_query_t *dynamic_material;  /**< Shapes with DynamicMaterial, self or up, and no owned
                                     *   DynamicTransform */
    ecs_query_t *dynamic_texts;     /**< Texts with DynamicTransform */
    ecs_query_t *dynamic_text_materials; /**< Texts with DynamicMaterial, self or up */
    ecs_query_t *extended;          /**< Shapes with Sheen, ClearCoat, SpecularAnisotropy,
                                     *   DiffuseTransmission or Fresnel, self or up IsA, which
                                     *   need a mesh shader with their feature */
    ecs_query_t *fit_dynamic;       /**< Shapes with a TextureFit and DynamicTransform, self or
                                     *   up IsA, fitted every frame */
    ecs_vec_t fit_dirty;            /**< ecs_entity_t, shapes whose TextureFit may have changed */
    uint32_t text_mesh;         /**< Mesh handle of the glyph quad */
    ecs_vec_t batches;          /**< box_draw_batch_t by index */
    ecs_vec_t free_batches;     /**< int32_t, indices of batches not in use */
    ecs_map_t lookup;           /**< Key hash to the index of the first batch plus one */
    ecs_vec_t bindings;         /**< box_draw_binding_t by handle minus one */
    ecs_vec_t free_bindings;    /**< uint32_t, handles of bindings not in use */
    ecs_map_t binding_lookup;   /**< Hash of a binding key to the handle of the first binding
                                 *   with it */
    ecs_vec_t dirty;            /**< ecs_entity_t, entities whose instance may have changed */
    ecs_vec_t moved;            /**< box_draw_moved_t, roots of changed subtrees */
    ecs_map_t pending;          /**< Root of a changed subtree to its index in moved plus one,
                                 *   during a walk of more than one root */
    ecs_vec_t walk;             /**< box_draw_walk_t, stack of a subtree walk */
    ecs_vec_t fade_links;       /**< box_draw_fade_link_t, ancestors of the subtree walks */
    ecs_map_t lod_indices;      /**< Mesh indices used to estimate detail cost */
    ecs_map_t meshes;           /**< Mesh handles the backend received, to 1, or to
                                 *   BOX_DRAWS_MESH_EDGES when it received their edge adjacency
                                 *   too */
    ecs_vec_t released;         /**< uint32_t, meshes to release this frame */
    uint64_t meshes_releases;   /**< box_mesh_cache_releases the meshes were last checked at */
    int32_t meshes_checked;     /**< Meshes in meshes when they were last checked, -1 after a
                                 *   check that released some, whose levels of detail it frees */
    ecs_vec_t blended;          /**< int32_t, blended batches the frame draws */
    ecs_vec_t sorted;           /**< box_draw_sorted_t, blended instances of one view */
    ecs_vec_t outlines;         /**< box_render_outline_t, outlined instances of one view */
    box_draw_store_t stores[BOX_DRAWS_STORES]; /**< Instance pages of the batches, by layout */
    box_draw_materials_t materials; /**< The material table */
    uint32_t changes_size;      /**< Bytes of the change buffer, 0 before it is created */
    const box_textures_t *textures; /**< Registry the texture handles resolve from in a send */
    const ecs_world_t *world;   /**< World of the send, whose surfaces render texture entities */
    dvec3 origin;               /**< Render origin of the extract (box_render_origin) */
    bool order_dirty;           /**< The entities or the hierarchy changed since the order */
    bool runs_dirty;            /**< 2D slots moved since the runs were made */
    ecs_vec_t order;            /**< box_draw_order_t, the entities with 2D slots in order */
    ecs_map_t ordered;          /**< Entity of the order to 1 */
    ecs_vec_t order_keys;       /**< uint64_t, the paths of the order */
    ecs_vec_t order_nodes;      /**< box_draw_order_node_t of the entities of the order and of
                                 *   their ancestors */
    ecs_map_t paths;            /**< Entity of the order or ancestor of one to its node */
    ecs_vec_t runs;             /**< box_draw_run_t, the order as runs of consecutive slots */
    ecs_vec_t ordered_parents;  /**< box_draw_parent_t, parents the order read the order of */
    ecs_vec_t ordered_children; /**< ecs_entity_t, children of ordered_parents as read */
    ecs_map_t ranks;            /**< Child to its rank, while the order is made */
    ecs_map_t parents;          /**< Parents whose children have a rank, while the order is made */
    ecs_map_t tree_ranks;       /**< Tree of the order to its next rank and its count of ranks,
                                 *   while the runs are made */
    ecs_map_t overlays;         /**< Clipped overlays (LayoutFloat.clip) to 1 and floats with
                                 *   hide_clipped to 2, so a set LayoutFloat changes the order or
                                 *   the clip indices of the subtree only when these changed */
    int32_t generation;         /**< Generation of the packets the state was sent with */
    box_render_draws_stats_t stats; /**< Counters of the last extract */
    box_draw_clips_t clips;     /**< The clip areas of the 2D draws */
    const ecs_table_t *scene_table; /**< Table whose entities share scene_of while processing */
    ecs_entity_t scene_of;      /**< Scene of the entities of scene_table */
    ecs_vec_t shadow_regions;   /**< box_render_shadow_region_t, the bounds shadow casters had
                                 *   and have after their changes, which the light extract takes */
    ecs_vec_t shadow_materials; /**< uint32_t, slots of the material table whose cutoff or UV
                                 *   transform, which alpha tested casters read, changed in this
                                 *   extract while recording */
    bool shadow_record;         /**< Record shadow_regions, while a scene keeps shadow tiles or
                                 *   a view renders shadows */
    bool shadow_dynamic;        /**< Also record those of dynamic casters and of where the wind
                                 *   moves casters, while a scene keeps shadow tiles */
    bool wind_blew;             /**< The wind blew in the last extract, so the swaying casters
                                 *   render their shadows once more where they came to rest */
    uint32_t sways;             /**< Changes of a WindSway since the start, which date the
                                 *   wind_reach of the wind batches */
    int32_t box_shadows;        /**< BoxShadowSlot values with a batch, so the paths every 2D
                                 *   shape takes (the runs, the transitions) skip the lookup of
                                 *   the slot while no shadow is drawn */
    ecs_vec_t planets;          /**< ecs_entity_t by planet light slot minus one: the entities
                                 *   with a PlanetAtmosphere whose meshes took the slot, 0 for a
                                 *   free one */
    ecs_vec_t movers;           /**< box_draw_mover_t by index of the mover registry, index 0
                                 *   the identity */
    box_transform_movers_t *registry; /**< The mover registry of the world */
    int32_t mover_watch;        /**< Reader of the moved list of the registry */
    ecs_vec_t movers_moved;     /**< uint32_t, indices of the movers with moved set */
    uint32_t movers_size;       /**< Records the mover table on the GPU holds, 0 before it is
                                 *   created */
    bool movers_dirty;          /**< A mover moved or joined since the table was last sent */
    ecs_map_t locals;           /**< Entity under a mover to the hash of the local transform
                                 *   its subtree was last written with */
    ecs_map_t frame_poses;      /**< Texture frame to its index in frame_cache plus one */
    ecs_vec_t frame_cache;      /**< box_draw_frame_pose_t, the frames of the live records */
    int64_t tick;               /**< Extracts run, which tells the frame poses of this one apart */
    ecs_map_t cards;            /**< Instance of the prefab of an impostor to the index of its
                                 *   card in card_list */
    ecs_vec_t card_list;        /**< box_draw_card_t, the cards: the slots in the card batches
                                 *   of the impostors that the instances draw */
    ecs_map_t impostors;        /**< Entity with Impostor to the prefab and range of its cards */
    ecs_map_t card_sources;     /**< Prefab of the cards of an impostor to the impostor */
    ecs_vec_t cards_dirty;      /**< ecs_entity_t, instances whose card may have changed */
    ecs_vec_t placed_scratch_handles; /**< Reusable list of placed slot handles */
    ecs_vec_t placed_scratch_first; /**< Reusable offsets into the placed slot list */
    ecs_vec_t placed_slots;     /**< DrawSlot of each handle of a slot of a placed batch */
    ecs_vec_t placed_free;      /**< int32_t, handles of placed_slots given back */
    ecs_map_t placed_tiles;     /**< Hash of an area and a tile to its box_draw_placed_tile_t */
    ecs_vec_t placed_visuals;   /**< box_pcg_visual_t of this extract */
    ecs_map_t placed_sources;   /**< Entities whose changes invalidate placed parts */
    ecs_map_t placed_keys;      /**< Hash of a part entity, area and impostor to its index in
                                 *   placed_parts plus one, while placed_revision is unchanged */
    ecs_vec_t placed_parts;     /**< box_draw_placed_part_t, the keys of the parts found since
                                 *   placed_revision last changed */
    uint64_t placed_revision;   /**< Raised by a change that may change the key or shading of a
                                 *   part: of a prefab or a disabled entity, of the Opacity or
                                 *   Tint of an ancestor, of a scene, a shader or an impostor */
    uint64_t placed_found;      /**< placed_revision placed_parts were found at */
    int64_t placed_tick;        /**< Updates of the placed slots */
    ecs_entity_t placed_impostor; /**< Impostor whose cards end the range of the placed part
                                 *   whose key is found, 0 for none */
    uint64_t record_globals;    /**< Hash of what every record of the extract is made from: the
                                 *   origin and the serials of the texture handles and targets */
} box_render_draws_t;

/** Get the state of the draw extract of a world. While ecs_fini deletes the entities the state
 * keeps the slots of the deleted ones until it is freed whole, so the world has none.
 *
 * @param world The world
 * @return The state, NULL without the draw extract or while the world is deleted
 */
box_render_draws_t* box_draws_state(
    const ecs_world_t *world);

/** Put the planet light slot of an instance above the slot of the material table it renders
 * with, as box_render_mesh_shading_t.material holds them.
 *
 * @param material Slot of the material table
 * @param planet Planet light slot, 0 for none
 * @return The material word of the shading
 */
static inline uint32_t box_draws_planet_material(
    uint32_t material,
    uint32_t planet)
{
    return (material & BOX_RENDER_MESH_MATERIAL_MASK) |
        (planet << BOX_RENDER_MESH_MATERIAL_BITS);
}

/** Get the planet light slot of a PlanetAtmosphere entity, taking the lowest free one when it
 * has none.
 *
 * @param d The state
 * @param planet The entity with the PlanetAtmosphere
 * @return The slot, 0 when every slot below BOX_RENDER_PLANET_LIGHT_MAX is taken
 */
uint32_t box_draws_planet_slot(
    box_render_draws_t *d,
    ecs_entity_t planet);

/** Find the nearest entity with a PlanetAtmosphere at or above an entity along ChildOf.
 *
 * @param world The world
 * @param e The entity
 * @return The entity with the PlanetAtmosphere, 0 for none or without box.atmosphere
 */
ecs_entity_t box_draws_planet_of(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Get the material components the shading of a 2D shape is written from.
 *
 * @param world The world
 * @param e The entity
 * @param s Its DrawSlot, whose fade, tints, clip and rank are read
 * @param out Receives the material
 */
void box_draws_shape_material(
    const ecs_world_t *world,
    ecs_entity_t e,
    const DrawSlot *s,
    box_draw_material_t *out);

/** Add a shape to the changed entities, as box_draws_mark.
 *
 * @param world The world
 * @param d The state
 * @param e The entity
 * @param kinds box_draw_kind_t, the streams the change writes
 * @return Its DrawSlot, NULL when it has none
 */
DrawSlot* box_draws_mark_slot(
    ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e,
    uint8_t kinds);

/** Add a shape to the changed entities unless it is in the list, with the streams its change
 * writes.
 *
 * @param world The world
 * @param d The state
 * @param e The entity
 * @param kinds box_draw_kind_t, the streams the change writes
 */
void box_draws_mark(
    ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e,
    uint8_t kinds);

/** Register an observer of the instanced batches, which runs with the state as it->ctx while
 * the world has it.
 *
 * @param world The world
 * @param name Name of the observer
 * @param desc Terms and events of the observer
 * @param callback What the observer does
 */
void box_draws_observer(
    ecs_world_t *world,
    const char *name,
    ecs_observer_desc_t desc,
    ecs_iter_action_t callback);

/** Register the observers and the system that keep the TextureFit of the round shapes with a
 * MappingFit TextureMapping and the TextureLengths of the shapes with a MappingObject one up to
 * date (texture_fit.c).
 *
 * @param world The world
 * @param d The state
 */
void box_draws_fit_init(
    ecs_world_t *world,
    box_render_draws_t *d);

/** Free the queue of the shapes to fit.
 *
 * @param d The state
 */
void box_draws_fit_fini(
    box_render_draws_t *d);

/** Compute the batch key of a shape.
 *
 * A shape under an active Opacity transition (TransitionOpacity) is keyed as if its alpha were
 * below 1. A 3D shape draws with the MeshShader of its scene that matches what it needs
 * (box_render_variant_match), a terrain tile with the terrain shader of its scene.
 *
 * A 3D shape with Transmission, Distortion (box_draws_distorted) or Water whose shader has it
 * is transmissive: it draws in the sorted blended pass, is not alpha tested and casts no
 * shadow, whatever BlendMode, Opacity and AlphaCutoff.
 *
 * @param world The world
 * @param d The state
 * @param e The entity
 * @param shape Its mesh
 * @param surface Its surface, NULL for none
 * @param material Its material (box_draws_shape_material), whose alpha, 2D shape, alpha test,
 *   vertex reveal and transmission the key follows
 * @param key Receives the key
 * @return Whether the shape is drawn, false for a 3D shape no MeshShader of its scene can draw
 */
bool box_draws_key(
    ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e,
    const ShapeMesh *shape,
    const ShapeSurface *surface,
    const box_draw_material_t *material,
    box_draw_key_t *key);

/** Bring the tiles that draw of every Terrain into the batch of their terrain: one instance per
 * tile, written again when the tiles of the terrain changed (box_terrain_tiles_version), its
 * key or its shading changed. The batches of terrains that lost their tiles are emptied.
 *
 * @param world The world
 * @param d The state
 */
void box_render_terrain_draws(
    ecs_world_t *world,
    box_render_draws_t *d);

/** List the instances of the draw of a batch of Terrain tiles nearest to the camera of the first
 * view of its scene first, so the near tiles hide the far ones in the depth test; the draw of
 * any other batch keeps the order of its slots.
 *
 * @param p The packet
 * @param d The state
 * @param b The batch
 * @param out The draw of the batch
 */
void box_draws_send_nearest(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_draw_batch_t *b,
    box_render_batch_t *out);

#endif
