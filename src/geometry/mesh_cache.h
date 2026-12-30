/**
 * @file geometry/mesh_cache.h
 * @brief Private mesh cache of box.geometry: shape registry, cached meshes and resolved shapes.
 */

#ifndef BOX_GEOMETRY_MESH_CACHE_H
#define BOX_GEOMETRY_MESH_CACHE_H

#include <box.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Mesh cache of a world, owned by the type hooks of ShapeMesh */
typedef struct box_mesh_cache_t box_mesh_cache_t;

/** Check whether the Bevel of the value of a Bevel variant rounds no edge of its host.
 *
 * @param value The host value followed by the Bevel
 * @param ctx The context of the registration of the variant
 * @return True when the host resolves as a plain host
 */
typedef bool (*box_bevel_flat_fn)(
    const void *value,
    void *ctx);

/** Copy a shape value into memory of the size of the shape, deep copying what it owns.
 *
 * @param dst The memory to copy into
 * @param src The value
 */
typedef void (*box_shape_value_copy_fn)(
    void *dst,
    const void *src);

/** Free what a shape value copied with box_shape_value_copy_fn owns.
 *
 * @param value The value
 */
typedef void (*box_shape_value_fini_fn)(
    void *value);

/** Registered shape */
typedef struct box_shape_t {
    const ecs_world_t *world; /**< World passed to the shape callbacks */
    box_shape_desc_t desc;   /**< Registration */
    ecs_size_t size;         /**< Size of the shape component */
    box_mesh_cache_t *cache; /**< Cache the shape resolves through */
    ecs_entity_t host;       /**< Shape a Bevel variant rounds, 0 for other shapes */
    ecs_size_t host_size;    /**< Size of the host value at the start of a variant value */
    ecs_size_t bevel_offset; /**< Offset of the Bevel in the value of a Bevel variant */
    box_bevel_flat_fn flat;  /**< Whether a variant value rounds nothing */
    struct box_shape_t *bevel; /**< Bevel variant of a host shape, which resolves the entities
                              *   of the host that have a Bevel, NULL for other shapes */
    bool authored_lods;         /**< Whether the shape supplies its own detail levels */
    float (*lod_limit)(const box_shape_key_t *key); /**< Maximum detail reduction for this key */
    bool (*distance_lod)(const box_shape_key_t *key); /**< Use distance to select detail for this
                                 *   key */
    bool (*has_lod)(const void *value); /**< Test whether the value supports detail reduction */
    box_shape_value_copy_fn value_copy; /**< Deep copy of a value kept to generate its levels
                                         *   of detail from, NULL to copy its bytes */
    box_shape_value_fini_fn value_fini; /**< Frees a value copied with value_copy */
} box_shape_t;

/** Storage for a key of any registered size, with the surface of a baked mesh after it */
typedef union box_shape_key_buf_t {
    box_shape_key_t key;                 /**< The key */
    char bytes[BOX_SHAPE_KEY_SIZE_MAX + 20 * ECS_SIZEOF(vec4) +
        ECS_SIZEOF(Courses) + ECS_SIZEOF(Box)]; /**< Room for the largest key and
                                          *   the surface vectors of a baked mesh */
} box_shape_key_buf_t;

/** Shape and optional masonry settings used for mesh generation */
typedef struct box_shape_value_t {
    const void *ptr;            /**< Value of the shape component */
    const Courses *courses;     /**< Masonry settings, NULL for a plain mesh */
    ecs_entity_t entity;        /**< Entity supplying the shape */
} box_shape_value_t;

/** Inputs to the cached key of a mesh with optional courses */
typedef struct box_mesh_key_t {
    box_shape_key_buf_t *buf;   /**< Storage for the shape key */
    const Courses *courses;     /**< Masonry settings included in the key */
} box_mesh_key_t;

/** Append the masonry for a shape to its base mesh.
 *
 * @param in Input shape and generation settings
 * @param component Type of the host shape
 * @param courses Masonry settings
 * @param mesh Mesh data
 */
void box_mesh_courses(
    const box_shape_input_t *in,
    ecs_entity_t component,
    const Courses *courses,
    box_mesh_t *mesh);

/** Mesh and instance scale an entity's shape resolved to; holds a reference to the mesh */
typedef struct ShapeMesh {
    uint32_t mesh; /**< Mesh handle, 0 for none */
    vec3 scale;    /**< Instance scale applied to the unit mesh */
    uint32_t cuts;              /**< Offset of the cutout list, 0 for none */
} ShapeMesh;

enum { BoxCutPage = 4096 / sizeof(vec4) };

/** Shared table of cutouts applied to meshes in the world */
typedef struct BoxCutTable {
    ecs_vec_t data;             /**< Packed headers, bounds and shape records */
    ecs_vec_t sources;          /**< Source entities indexed by record */
    ecs_vec_t masks;            /**< Retained projection masks */
    ecs_vec_t pages;            /**< Change revisions by page */
    uint64_t revision;          /**< Revision of the published table */
    struct box_cut_scan_t *scan; /**< State of the collection, owned by CollectCuts */
} BoxCutTable;

extern ECS_COMPONENT_DECLARE(BoxCutTable);

/** Collect the cutouts below an entity again, whose Position or Rotation was written without an
 * event, as those of a RigidBody are.
 *
 * @param w The world
 * @param e The entity that moved
 */
void box_cut_moved(
    const ecs_world_t *w,
    ecs_entity_t e);

/** Test whether a point has been cut out of a target.
 *
 * @param w The world
 * @param offset Offset in the cutout table
 * @param world Point in world space
 * @return True inside any cutout
 */
bool box_cut_contains(
    const ecs_world_t *w,
    uint32_t offset,
    const vec3 world);

/** Test for cutouts excluding those below a given source.
 *
 * @param w The world
 * @param offset Offset in the cutout table
 * @param world Point in world space
 * @param ignore Source entity to skip
 * @return True inside an included cutout
 */
bool box_cut_contains_except(
    const ecs_world_t *w,
    uint32_t offset,
    const vec3 world,
    ecs_entity_t ignore);

/** Component id of ShapeMesh */
extern ECS_COMPONENT_DECLARE(ShapeMesh);

/** Surface an entity's shape resolved to, added with the shapes that have one (Sweep, Terrain
 * tiles, Skin): written before ShapeMesh, which is modified whenever the surface changes. The
 * assets of the surface belong to the mesh of the ShapeMesh of the entity. */
typedef struct ShapeSurface {
    box_surface_data_t surface; /**< Parameters of the surface, p[0][0] is 0 for none */
    vec3 min;      /**< Minimum of the local bounds of the surface */
    vec3 max;      /**< Maximum of the local bounds of the surface */
} ShapeSurface;

/** Component id of ShapeSurface */
extern ECS_COMPONENT_DECLARE(ShapeSurface);

/** Value of the Bevel variant of a Box: the Box and the Bevel of an entity */
typedef struct box_bevel_value_t {
    Box box;      /**< Size of the box */
    Bevel bevel;  /**< Edge radii */
} box_bevel_value_t;

/** Value of the Bevel variant of a Cylinder or a Cone, which share a layout */
typedef struct box_bevel_cylinder_t {
    Cylinder host; /**< The shape */
    Bevel bevel;   /**< Rim radii */
} box_bevel_cylinder_t;

/** Value of the Bevel variant of a Frustum */
typedef struct box_bevel_frustum_t {
    Frustum host; /**< The shape */
    Bevel bevel;  /**< Rim radii */
} box_bevel_frustum_t;

/** Value of the Bevel variant of a Tube */
typedef struct box_bevel_tube_t {
    Tube host;   /**< The shape */
    Bevel bevel; /**< Rim radii */
} box_bevel_tube_t;

/** Value of the Bevel variant of a TrianglePrism or RightTrianglePrism */
typedef struct box_bevel_prism_t {
    TrianglePrism host; /**< The shape */
    Bevel bevel;        /**< Edge radius */
} box_bevel_prism_t;

/** Value of the Bevel variant of a ProfileExtrusion */
typedef struct box_bevel_extrusion_t {
    ProfileExtrusion host; /**< The shape */
    Bevel bevel;           /**< Cap edge radii */
} box_bevel_extrusion_t;

void box_geometry_validation_init(ecs_world_t *world);

/** Create an empty mesh cache.
 *
 * @return The cache
 */
box_mesh_cache_t* box_mesh_cache_new(void);

/** Free a mesh cache with its shapes and meshes.
 *
 * @param ctx The cache
 */
void box_mesh_cache_free(
    void *ctx);

/** Get the mesh cache of a world.
 *
 * @param world The world
 * @return The cache, NULL when box.geometry was not imported
 */
box_mesh_cache_t* box_mesh_cache_of(
    const ecs_world_t *world);

/** Look up or generate the mesh of a shape value and take a reference to it.
 *
 * @param cache The cache
 * @param shape The shape
 * @param value The shape component value
 * @return The mesh handle
 */
uint32_t box_mesh_cache_acquire(
    box_mesh_cache_t *cache,
    const box_shape_t *shape,
    const void *value);

/** Look up or generate the mesh of a shape value with its surface and take a reference to it.
 *
 * The grid of a Sweep, Loft, Lathe, EllipsoidShell, TorusShell or BeveledPrism is sampled on its
 * surface, keyed by shape and surface: the mesh has its positions, normals and the material
 * region of each vertex in surface_assets, which stay with the mesh for the CPU.
 *
 * @param cache The cache
 * @param shape The shape
 * @param value The shape component value
 * @param surface Receives the surface of the value, its assets borrowed from the mesh; may be
 * NULL
 * @param min Receives the minimum of the local bounds of the surface; may be NULL
 * @param max Receives the maximum of the local bounds of the surface; may be NULL
 * @return The mesh handle
 */
uint32_t box_mesh_cache_acquire_surface(
    box_mesh_cache_t *cache,
    const box_shape_t *shape,
    box_shape_value_t value,
    box_surface_data_t *surface,
    vec3 min,
    vec3 max);

/** Take another reference to a mesh.
 *
 * @param cache The cache
 * @param handle The mesh handle, 0 is ignored
 */
void box_mesh_cache_keep(
    box_mesh_cache_t *cache,
    uint32_t handle);

/** Drop a reference to a mesh, freeing it with the last one.
 *
 * @param cache The cache
 * @param handle The mesh handle, 0 is ignored
 */
void box_mesh_cache_release(
    box_mesh_cache_t *cache,
    uint32_t handle);

/** Take a reference to a mesh for a module that follows it, such as the renderer that uploaded
 * it or picking that built its triangle hierarchy, as opposed to a shape that uses it.
 *
 * Each such module drops its own hold once box_mesh_cache_users reports no users; the mesh is
 * freed with the last reference, whichever module drops it.
 *
 * @param cache The cache
 * @param handle The mesh handle, 0 is ignored
 */
void box_mesh_cache_hold(
    box_mesh_cache_t *cache,
    uint32_t handle);

/** Drop a hold taken with box_mesh_cache_hold, freeing the mesh with its last reference.
 *
 * @param cache The cache
 * @param handle The mesh handle, 0 is ignored
 */
void box_mesh_cache_unhold(
    box_mesh_cache_t *cache,
    uint32_t handle);

/** Get the references dropped from the meshes of a cache since it was created, which change
 * when a mesh may have lost its last user.
 *
 * @param cache The cache
 * @return The references dropped
 */
uint64_t box_mesh_cache_releases(
    const box_mesh_cache_t *cache);

/** Move the baked meshes of a cache of another world that this cache does not have into it, so
 * that shapes of the same key find them instead of baking them again. The other cache keeps its
 * entries, without their meshes: nothing may draw or measure them any more.
 *
 * @param cache The cache
 * @param from The cache of the other world, whose shapes are registered in this one too
 * @param handles Vector of uint32_t the moved handles are appended to; the caller releases each
 * @return Number of meshes moved
 */
int32_t box_mesh_cache_adopt(
    box_mesh_cache_t *cache,
    box_mesh_cache_t *from,
    ecs_vec_t *handles);

/** Get the number of references to a mesh that are not holds: the shapes that use it.
 *
 * @param cache The cache
 * @param handle The mesh handle
 * @return The number of users, 0 when the handle is not alive or only held
 */
int32_t box_mesh_cache_users(
    const box_mesh_cache_t *cache,
    uint32_t handle);

/** Get the mesh of a level of detail of a mesh, generating it on the first request.
 *
 * Level 0 is the mesh itself. Each level halves the segment counts of the level before it
 * (box_shape_desc_t.key); a level whose key does not change is the mesh of the level before,
 * and equal keys share one mesh.
 *
 * A mesh baked from a surface has levels baked from the surface of each level. The mesh holds a
 * reference to each of its levels, which are released with its last reference; the caller takes
 * none.
 *
 * @param cache The cache
 * @param handle The mesh handle, of level 0
 * @param level The level, clamped to BOX_LOD_LEVELS_MAX - 1
 * @return The handle of the level, the handle itself for level 0, a mesh of a shape without
 * levels of detail and a mesh not acquired from a shape value; 0 for handle 0
 */
uint32_t box_mesh_cache_lod(
    box_mesh_cache_t *cache,
    uint32_t handle,
    int32_t level);

/** Choose the mesh for a requested view detail level.
 *
 * @param cache Mesh cache
 * @param handle Resource handle
 * @param level Level of detail
 * @param projected Whether to use projected size
 * @return Resolved mesh handle
 */
uint32_t box_mesh_cache_lod_for_view(
    box_mesh_cache_t *cache,
    uint32_t handle,
    int32_t level,
    bool projected);

/** Get the key a cached mesh was generated from.
 *
 * @param cache The cache
 * @param handle The mesh handle
 * @return The key, NULL when the handle is not alive
 */
const box_shape_key_t* box_mesh_cache_key(
    const box_mesh_cache_t *cache,
    uint32_t handle);

/** Get the shape component a cached mesh was generated for.
 *
 * @param cache The cache
 * @param handle The mesh handle
 * @return The component, the pair (Bevel, host) for the Bevel variant of a host; 0 when the
 * handle is not alive or the mesh was not generated from a shape value
 */
ecs_entity_t box_mesh_cache_component(
    const box_mesh_cache_t *cache,
    uint32_t handle);

/** Halve a segment count once per level of detail, never below a floor; a count that is
 * already below the floor stays as it is.
 *
 * @param count The count of level 0
 * @param floor The smallest count of the shape
 * @param level The level
 * @return The count of the level
 */
int32_t box_shape_lod_count(
    int32_t count,
    int32_t floor,
    int32_t level);

/** Get a cached mesh.
 *
 * @param cache The cache
 * @param handle The mesh handle
 * @return The mesh, NULL when the handle is not alive
 */
const box_mesh_t* box_mesh_cache_get(
    const box_mesh_cache_t *cache,
    uint32_t handle);

/** Get the box_mesh_check flags of a cached mesh, computed once when it is generated.
 *
 * @param cache The cache
 * @param handle The mesh handle
 * @return The flags, 0 when the handle is not alive
 */
uint32_t box_mesh_cache_check(
    const box_mesh_cache_t *cache,
    uint32_t handle);

/** Get the number of meshes alive in the cache.
 *
 * @param cache The cache
 * @return The mesh count
 */
int32_t box_mesh_cache_count(
    const box_mesh_cache_t *cache);

/** Counters of a mesh cache since it was created */
typedef struct box_mesh_cache_stats_t {
    int64_t acquired;   /**< Meshes acquired from a shape value, found or generated */
    int64_t generated;  /**< Meshes generated because the cache did not hold them */
    double generate_ms; /**< Milliseconds spent generating them */
} box_mesh_cache_stats_t;

/** Get the counters of a cache.
 *
 * @param cache The cache
 * @param stats Receives the counters
 */
void box_mesh_cache_stats(
    const box_mesh_cache_t *cache,
    box_mesh_cache_stats_t *stats);

/** Add a shape to the registry of a cache.
 *
 * @param cache The cache
 * @param desc The shape registration
 * @return The shape, NULL when the component is already registered
 */
box_shape_t* box_mesh_cache_add_shape(
    box_mesh_cache_t *cache,
    const box_shape_desc_t *desc);

/** Find a registered shape.
 *
 * @param cache The cache
 * @param component The shape component
 * @return The shape, NULL when the component is not registered
 */
box_shape_t* box_mesh_cache_shape(
    const box_mesh_cache_t *cache,
    ecs_entity_t component);

/** Resolve a shape value to a mesh and an instance scale and write it to the ShapeMesh of an
 * entity, releasing the mesh it had.
 *
 * @param world The world
 * @param stage The stage for structural changes
 * @param shape The shape
 * @param e The entity
 * @param value The shape value
 */
void box_shape_apply(
    ecs_world_t *world,
    ecs_world_t *stage,
    const box_shape_t *shape,
    ecs_entity_t e,
    const void *value);

/** Check whether a Bevel rounds no edge of a Box, so that its Box resolves as a plain Box.
 *
 * @param bevel The bevel
 * @return True when every radius that applies is 0, negative or not finite
 */
bool box_bevel_flat(
    const Bevel *bevel);

/** Get the radius of a rim: the radius of every edge when it is not 0, else the rim's own.
 *
 * @param bevel The bevel
 * @param rim The rim's own radius, top or bottom
 * @return The radius, negative and non-finite radii as 0
 */
float box_bevel_rim(
    const Bevel *bevel,
    float rim);

/** Resolve a tessellation step count.
 *
 * @param value The requested step count
 * @param fallback The step count to use if value is not positive
 * @return The fallback, or value clamped to [3, 256]
 */
int box_shape_steps(
    int value,
    int fallback);

/** Get why the footprint of a BeveledPrism cannot be resolved.
 *
 * @param prism The prism
 * @return The reason, NULL for a strictly convex triangle or quad
 */
const char* box_prism_footprint_error(
    const BeveledPrism *prism);

/** Get the subdivisions per rounded edge of a Bevel.
 *
 * @param bevel The bevel
 * @return The subdivisions, from 1 to 64
 */
int32_t box_bevel_segments(
    const Bevel *bevel);

/** Add the Bevel variant of a host shape: a cached shape whose value is the host value followed
 * by a Bevel, keyed under the pair (Bevel, host), through which the host resolves its entities
 * that have a Bevel. The host must be registered first.
 *
 * @param world The world
 * @param desc The key, generator, scale and surface functions of the variant
 * @param host The host shape component
 * @param host_size Size of the host value
 * @param offset Offset of the Bevel in the variant value
 * @param size Size of the variant value
 * @param flat Whether a variant value rounds nothing, so that it resolves as the plain host
 * @return The variant, NULL when it is already registered
 */
box_shape_t* box_geometry_bevel_host(
    ecs_world_t *world,
    const box_shape_desc_t *desc,
    ecs_entity_t host,
    ecs_size_t host_size,
    ecs_size_t offset,
    ecs_size_t size,
    box_bevel_flat_fn flat);

/** Get the region of a vertex of the mesh of a ProfileExtrusion as the shaders classify it.
 *
 * Caps carry a vertical normal without a horizontal part, which no wall or rim vertex has; the
 * vertices of the holes carry a u offset of 2.
 *
 * @param vertex The vertex
 * @return SurfaceOuter, SurfaceInner, SurfaceStart or SurfaceEnd
 */
int32_t box_profile_region(
    const box_vertex_t *vertex);

/** Free the arrays of a mesh.
 *
 * @param mesh The mesh
 */
void box_mesh_fini(
    box_mesh_t *mesh);

/** Compute the bounds of a mesh from its vertices.
 *
 * @param mesh The mesh
 */
void box_mesh_bounds(
    box_mesh_t *mesh);

/** Flags of the check of the triangles of a mesh (box_mesh_check) */
typedef enum box_mesh_check_t {
    BoxMeshIndexOutOfRange = 1 << 0, /**< A triangle has an index out of range */
    BoxMeshNotFinite = 1 << 1,       /**< A triangle has a vertex that is not finite */
    BoxMeshNormalX = 1 << 2,         /**< A triangle has a normal with an X component */
    BoxMeshNormalY = 1 << 3,         /**< A triangle has a normal with a Y component */
    BoxMeshNormalZ = 1 << 4          /**< A triangle has a normal with a Z component */
} box_mesh_check_t;

/** Check the triangles of a mesh: indices in range, finite vertices and the axes along which
 * any triangle has a normal component. A scale keeps a triangle visible when it keeps such a
 * component: the X component of a normal scales with sy * sz, and likewise for Y and Z.
 *
 * @param mesh The mesh
 * @return The box_mesh_check_t flags of the mesh
 */
uint32_t box_mesh_check(
    const box_mesh_t *mesh);

/** Replace a mesh with unshared vertices per triangle that carry the face normal.
 *
 * @param mesh The mesh
 */
void box_mesh_facet(
    box_mesh_t *mesh);

/** Register the built-in 3D shapes.
 *
 * @param world The world
 */
void box_geometry_shapes_init(
    ecs_world_t *world);

/** Register the Star shape through the public registration API.
 *
 * @param world The world
 */
void box_geometry_star_init(
    ecs_world_t *world);

/** Register the Arch, ArchPanel and Stairs shapes and the script function arch_opening.
 *
 * @param world The world
 */
void box_geometry_architecture_init(
    ecs_world_t *world);

/** Register the Roof shape and the script functions roof_edge and roof_height.
 *
 * @param world The world
 */
void box_geometry_roof_init(
    ecs_world_t *world);

void box_shape_mesh_release(box_mesh_cache_t *cache, const ShapeMesh *shape);
void box_geometry_surfaces_init(ecs_world_t *world);
void box_surface_build_frames(const box_surface_data_t *data, vec4 *frames, int steps);

/** Store in the w of each sweep frame the path parameter at the arc length fraction of the frame
 * (frame j of steps sits at fraction j / steps), the inverse of the cumulative length table of
 * the path sampled at the frame steps, and return the length of the path.
 *
 * @param data The surface data with the path packed
 * @param frames The frames from box_surface_build_frames
 * @param steps The number of frame steps
 * @param length Receives the length of the path
 */
void box_surface_build_lengths(const box_surface_data_t *data, vec4 *frames, int steps,
    float *length);

/** Path parameter of a Sweep at a fraction of the length of its path.
 *
 * @param data The surface data
 * @param s The fraction of the path length, 0..1
 * @return The path parameter, 0..1
 */
float box_surface_sweep_parameter(const box_surface_data_t *data, float s);

/** Find the segment boundaries of a Sweep path where its direction jumps, so that a ring can be
 * put on each. Joins within about half a degree, such as those of Catmull-Rom and smooth Bezier
 * paths, are not corners. The length is sampled as box_surface_build_lengths() samples it.
 *
 * @param data The surface data
 * @param parameters Receives the path parameter of each corner, room for the segment count
 * @param fractions Receives the length fraction of each corner, room for the segment count
 * @return The number of corners, in order along the path
 */
int box_surface_sweep_corners(const box_surface_data_t *data, float *parameters,
    float *fractions);

/** Length of the edge of a Sweep profile from a point to the next, with the Sweep scale.
 *
 * @param data The surface data
 * @param point The index of the point in the profile
 * @return The length of the edge, 0 for the last point of an open contour
 */
float box_surface_profile_edge(const box_surface_data_t *data, int point);

/** Length around the outer ring or the hole rings of a Sweep profile, with the Sweep scale.
 *
 * @param data The surface data
 * @param inner 1 for the holes, 0 for the outer ring
 * @return The length
 */
float box_surface_profile_length(const box_surface_data_t *data, int inner);

/** Profile parameter of a Sweep, as surface_boundary takes it, at a fraction of the length
 * around the outer ring or the hole rings of the profile.
 *
 * @param data The surface data
 * @param s The fraction of the length, 0..1
 * @param inner 1 for the holes, 0 for the outer ring
 * @return The profile parameter, 0..1
 */
float box_surface_profile_parameter(const box_surface_data_t *data, float s, int inner);
void box_surface_sample(const box_surface_data_t *data, int region,
    float u, float v, box_surface_sample_t *sample);

/** Position and unit normal of a point on a parametric surface, box_surface_sample without the
 * tangent.
 *
 * @param data The surface data
 * @param region The region of the surface
 * @param u The first surface parameter
 * @param v The second surface parameter
 * @param position Receives the position
 * @param normal Receives the unit normal
 */
void box_surface_point(const box_surface_data_t *data, int region,
    float u, float v, vec3 position, vec3 normal);
void box_surface_vertex(const ShapeSurface *shape, const box_vertex_t *vertex, vec3 position);
void box_surface_materials_apply(const ecs_world_t *world, ecs_entity_t e, ShapeSurface *shape);
void box_surface_materials_init(ecs_world_t *world);
void box_geometry_profiles_init(ecs_world_t *world);

/** Relationship from a shape to a path or profile it is built from: the asset observers mark
 * the shapes of a changed asset through it. Not inherited, an instance resolves its own. */
extern ECS_DECLARE(GeometryUses);

/** Append an asset a shape uses to a list, and the outer path and holes of a Profile2D.
 *
 * @param world The world
 * @param uses The ecs_entity_t list
 * @param asset The asset, 0 for none
 */
void box_geometry_uses_add(
    const ecs_world_t *world,
    ecs_vec_t *uses,
    ecs_entity_t asset);

/** Set the GeometryUses pairs of a shape to a list of assets, changing only those that differ.
 *
 * @param world The world
 * @param stage The stage for structural changes
 * @param e The shape
 * @param uses The ecs_entity_t list of assets
 */
void box_geometry_uses(
    const ecs_world_t *world,
    ecs_world_t *stage,
    ecs_entity_t e,
    const ecs_vec_t *uses);
void box_geometry_attachments_init(ecs_world_t *world);
bool box_profile_contains(const box_surface_data_t *d, float x, float z);
bool box_surface_enclosed(const ShapeSurface *shape, const box_mesh_t *mesh, const vec3 point);

/** Check whether a mesh already contains masonry.
 *
 * @param w The world
 * @param e Entity to inspect
 * @return True if courses were baked
 */
bool box_courses_baked(
    const ecs_world_t *w,
    ecs_entity_t e);

/** Generate a repeatable sample for a primitive.
 *
 * @param seed Random seed
 * @param i Sample index
 * @return Pseudorandom fraction
 */
float box_primitive_rand(
    int seed,
    int i);

/** Register the procedural primitive generators.
 *
 * @param w The world
 */
void box_primitive_import(
    ecs_world_t *w);

/** Register cutout tracking and the cutout update system.
 *
 * @param w The world
 */
void box_cut_import(
    ecs_world_t *w);

#ifdef __cplusplus
}
#endif

#endif
