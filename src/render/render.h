/**
 * @file render/render.h
 * @brief Render packets, the backend interface and the packet ring of the box.render sources.
 *
 * Main thread modules append to the packet of the frame during the RenderExtract phase; the
 * backend reads a submitted packet on the render thread, or on the main thread in a browser.
 */

#ifndef BOX_RENDER_INTERNAL_H
#define BOX_RENDER_INTERNAL_H

#include <box.h>

#include "render_packet.h"
#include "render_backend.h"
#include "../../etc/shaders/include/froxel.h"

/** Register the observers and the system that keep the shapes of the world in batches.
 *
 * Shapes are instanced in batches keyed by scene, mesh, pipeline and whether their transform
 * and their material are dynamic, which persist between frames.
 *
 * A mesh instance page holds a transform, a shading and a surface stream, a 2D page no surface
 * stream. The transforms of DynamicTransform shapes and the shading of DynamicMaterial shapes
 * upload every frame; the other streams upload the slots that changed through the scatter pass.
 *
 * @param world The world
 */
void box_render_draws_init(
    ecs_world_t *world);

/** Get the clip area of a ClipChildren element: its LayoutBounds, else its Rect, shrunk by its
 * Border.width on each side and with the corners rounded by its Border.radius less the width,
 * the inner edge of the border as the 2D shader draws it.
 *
 * Reads the target Border on the game thread: while a Border transition runs, the clipped
 * children keep the target width and corner radius, not the ones the border renders with.
 *
 * @param world The world
 * @param e The element
 * @param half Receives half the width and half the height of the area, 0 when it has neither
 * @return The corner radius, clamped to half the smaller side
 */
float box_render_clip_area(
    const ecs_world_t *world,
    ecs_entity_t e,
    float half[2]);

/** Check whether a world position is inside the clip areas of the ClipChildren ancestors of an
 * entity, in the local XY plane of each, as the 2D shader clips it; an empty area contains none.
 *
 * The ancestors of a floating element (LayoutFloat without clip) do not clip it, and nothing
 * inside a float that hides (box_render_float_hidden) contains the position.
 *
 * @param world The world
 * @param e The entity, whose own ClipChildren does not clip it
 * @param point The world position
 * @return Whether no ancestor clips the position away
 */
bool box_render_clip_contains(
    const ecs_world_t *world,
    ecs_entity_t e,
    const float point[3]);

/** Check whether a floating element hides while its anchor is clipped out (LayoutFloat with
 * hide_clipped and without clip).
 *
 * The anchor is clipped out when its ClipChildren ancestors, scroll views included, clip all of
 * it away (box_render_clip_hides without skipping scrolls), or it is inside a hiding float.
 *
 * @param world The world
 * @param e The entity
 * @return Whether it is such a float and its anchor is clipped out
 */
bool box_render_float_hidden(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Check whether the ClipChildren ancestors of an entity clip all of it away.
 *
 * Its bounds (its LayoutBounds, else its Rect, else its origin) have no part of positive size
 * inside the area of one of them. A clip with an empty area hides everything below it.
 *
 * A clip that scrolls (LayoutScroll) is skipped so Tab can scroll its content into view, and the
 * ancestors of a LayoutFloat that is not a clipped overlay do not clip it. Everything inside a
 * float that hides (box_render_float_hidden) is hidden.
 *
 * @param world The world
 * @param e The entity
 * @return Whether no part of it is drawn
 */
bool box_render_clip_hides(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Find the texture frame of an entity, whose space MappingFrame projects in: the entity itself
 * when it has TextureFrame, else the nearest ancestor with it.
 *
 * @param world The world
 * @param e The entity
 * @return The frame, 0 for none
 */
ecs_entity_t box_render_texture_frame(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Set the instances one batch holds before its shapes continue in another, for tests.
 *
 * A batch is one run of slots of an instance page, so the default of each store is its chunk,
 * the slots that keep every buffer of its pages within the 128 MiB storage binding every WebGPU
 * device supports.
 *
 * The size applies to every store, capped by the slots its layout allows (128 MiB over its
 * largest stride); shapes added after a change follow it.
 *
 * @param world The world
 * @param instances Instances per batch, at least 1
 */
void box_render_draws_chunk(
    ecs_world_t *world,
    int32_t instances);

/** Set the slots of an instance page, for tests.
 *
 * The default of each store is its chunk, 128 MiB over its largest stride, the storage binding
 * every WebGPU device supports; the size applies to every store, capped by the slots its layout
 * allows.
 *
 * A batch never spans pages, so a key also continues in another batch once a batch holds this
 * many shapes. Pages created after the change hold at most this many slots.
 *
 * @param world The world
 * @param slots Slots per page, at least 1
 */
void box_render_draws_page(
    ecs_world_t *world,
    int32_t slots);

/** Forget the texture entities surfaces render into, before the surfaces register them again.
 *
 * @param world The world
 */
void box_render_texture_targets_clear(
    ecs_world_t *world);

/** Register the texture entity a surface renders into, so materials that sample the entity
 * sample the image of the target of the surface.
 *
 * @param world The world
 * @param texture The texture entity
 * @param target Handle of the target
 */
void box_render_texture_target(
    ecs_world_t *world,
    ecs_entity_t texture,
    uint32_t target);

/** Get the texture handle of the image of the target that renders into a texture entity.
 *
 * @param world The world
 * @param texture The texture entity
 * @return BOX_RENDER_TEXTURE_TARGET with the target handle, 0 when no surface renders into it
 */
uint32_t box_render_texture_target_handle(
    const ecs_world_t *world,
    ecs_entity_t texture);

/** Register the system that sends loaded texture images to the backend.
 *
 * It also writes the anisotropy of the samplers into the packet, the largest one any surface
 * asks for, and loads every texture again when the backend changes.
 *
 * @param world The world
 */
void box_render_textures_init(
    ecs_world_t *world);

/** Take the texture graph readbacks the GPU backend delivered since the last call, with their
 * texture and node entities, without the ones the previews kept for
 * box_render_texture_graph_reads.
 *
 * @param world The world
 * @param out Receives box_render_texture_read_t
 * @return Whether the world renders with the GPU backend
 */
bool box_render_texture_graph_reads_take(
    ecs_world_t *world,
    ecs_vec_t *out);

/** Move the readbacks of other callers that the previews took along with theirs to the end of
 * a vector.
 *
 * @param world The world
 * @param out Receives box_render_texture_read_t
 */
void box_render_texture_previews_kept(
    ecs_world_t *world,
    ecs_vec_t *out);

/** Move the readbacks of the previews among the ones a caller of
 * box_render_texture_graph_reads took to the previews, which encode them in their next frame.
 *
 * @param world The world
 * @param out The readbacks, compacted
 * @param first Index of the first readback the caller took
 */
void box_render_texture_previews_filter(
    ecs_world_t *world,
    ecs_vec_t *out,
    int32_t first);

/** Bit set in the tickets of the readbacks of the TextureReadback copies */
#define BOX_RENDER_READBACK_TICKET (0x40000000u)

/** Bits of a ticket that tell its owner: the readback bit and the bit of the previews */
#define BOX_RENDER_READBACK_TICKET_MASK (0xC0000000u)

/** Move the readbacks of the previews in a vector to the previews, which encode them in their
 * next frame, and the others to the readbacks kept for box_render_texture_graph_reads.
 *
 * @param world The world
 * @param reads The readbacks, cleared
 */
void box_render_texture_previews_return(
    ecs_world_t *world,
    ecs_vec_t *reads);

/** Store the readbacks of the TextureReadback copies among the ones a caller took into their
 * copies, removing them from the vector.
 *
 * @param world The world
 * @param out The readbacks, compacted
 * @param first Index of the first readback the caller took
 */
void box_render_texture_readbacks_filter(
    ecs_world_t *world,
    ecs_vec_t *out,
    int32_t first);

/** Register the system that keeps the CPU copies of the textures with a TextureReadback after
 * every new revision of their image and writes TextureReadbackStatus. It runs after the texture
 * extract.
 *
 * @param world The world
 */
void box_render_texture_readbacks_init(
    ecs_world_t *world);

/** Register the system that reads back the nodes with a TextureNodePreview and writes their
 * TextureNodePreviewStatus, and TextureGraphStats. It runs after the texture extract.
 *
 * @param world The world
 */
void box_render_texture_previews_init(
    ecs_world_t *world);

/** Counters of the light extract of a world */
typedef struct box_render_lights_stats_t {
    int32_t scenes;             /**< Scenes that have lights */
    int32_t lights;             /**< Lights that light something, of every scene */
    int32_t culled;             /**< Point and spot lights no view of their scene sees */
    int64_t upload_bytes;       /**< Bytes the last extract uploaded into light buffers */
    int32_t shadow_tiles;       /**< Shadow atlas tiles of every scene */
    int32_t shadow_dropped;     /**< Shadow casting lights a view sees that got no tile */
} box_render_lights_stats_t;

/** Counters of the fog volume extract of a world */
typedef struct box_render_fog_stats_t {
    int32_t volumes;            /**< Fog volume records of every view */
    int32_t dropped;            /**< Fog volumes views saw beyond BOX_RENDER_FOG_VOLUMES_MAX */
} box_render_fog_stats_t;

/** State of the fog volume extract */
typedef struct box_render_fog_t box_render_fog_t;

/** Texels along each edge of the fog volume noise texture */
#define BOX_RENDER_FOG_NOISE_SIZE (BOX_FROXEL_NOISE_SIZE)

/** Give every view with a tree on in BvhDebug the boxes of those trees of the spatial index of
 * the scene of its camera, after the boxes of the views before it.
 *
 * @param world The world
 * @param p The packet
 */
void box_render_debug_bvh(
    const ecs_world_t *world,
    box_render_packet_t *p);

/** Give every view that culls by portals (CullSettings.portals, a perspective camera, a scene
 * with areas) the visibility block of what its camera sees, write its PortalStatus and
 * PortalTree, and the lines of its portal world (PortalDebug). A view that only draws lines or
 * keeps a frozen traversal gets no block.
 *
 * @param world The world
 * @param stage The stage of the extract system, which the statuses are set through
 * @param p The packet
 */
void box_render_portals(
    ecs_world_t *world,
    ecs_world_t *stage,
    box_render_packet_t *p);

/** Write the owner code of the area or portal that owns the instances of every batch of the
 * packet (box_render_batch_t.area), which the cull tests them against the visibility blocks of
 * the views with.
 *
 * @param world The world
 * @param p The packet, with its batches
 */
void box_render_portals_owners(
    ecs_world_t *world,
    box_render_packet_t *p);

/** Give the view of a capture whose camera no view renders the visibility block and the
 * stencil marks of what its camera sees, as a view of that camera that culls by portals has
 * them: water then draws only where the capture looks outdoors.
 *
 * @param world The world
 * @param p The packet
 * @param v The view of the capture, with its scene, camera data and view matrix
 * @param aspect The aspect ratio of the capture
 */
void box_render_portals_capture(
    ecs_world_t *world,
    box_render_packet_t *p,
    box_render_view_t *v,
    float aspect);

/** Axis the phase of the flutter of a vertex runs along, WIND_FLUTTER_AXIS of wind.wgsl */
#define BOX_RENDER_WIND_FLUTTER_AXIS {3.1f, 1.7f, 2.3f}

/** Period the flutter offset wraps to: 20 pi, over which the three sines of the flutter, at 1,
 * 1.3 and 0.7 times its phase, repeat */
#define BOX_RENDER_WIND_FLUTTER_PERIOD (62.83185307179586)

/** Smallest Wind.gust_scale the engine uses */
#define BOX_RENDER_WIND_GUST_SCALE_MIN (0.01f)

/** Smallest WindSway.height and flutter_reach a record keeps */
#define BOX_RENDER_WIND_MIN (1e-3f)

/** Relative amplitude of the sway of a plant around its lean, along the wind */
#define BOX_RENDER_WIND_SWAY (0.1f)

/** Relative amplitude of the sway of a plant across the wind */
#define BOX_RENDER_WIND_CROSS (0.06f)

/** Relative amplitude of the turn of a branch of a WindSway with pivots about the wind axis */
#define BOX_RENDER_WIND_BRANCH_CROSS (0.3f)

/** Frequency of the sway in Hz in a calm, and the Hz it gains per world unit per second of wind
 * speed, up to BOX_RENDER_WIND_SWAY_MAX */
#define BOX_RENDER_WIND_SWAY_BASE (0.25)
#define BOX_RENDER_WIND_SWAY_RATE (0.05)
#define BOX_RENDER_WIND_SWAY_MAX (1.5)

/** Rate of the wind clock in a calm, relative to its rate at BOX_WIND_FULL_SPEED: the rate grows
 * linearly from it to 1 at full speed, so a breeze of 2 m/s runs at a third */
#define BOX_RENDER_WIND_CLOCK_CALM (1.0 / 6.0)

/** Size of a cell of the grid the render origin and the instances are placed on, in meters */
#define BOX_RENDER_ORIGIN_CELL (1024.0)

/** Get the origin the renderer draws relative to in this frame (render/origin.c): a multiple of
 * BOX_RENDER_ORIGIN_CELL near the first focus (box_world_focus), moved to the nearest cell when the
 * focus is over a cell away on an axis, updated by the first call of a frame. 0 in the first cell.
 *
 * The GPU data of a frame is relative to it. The world space patterns of the shaders sample
 * the relative position plus this origin, which the CPU splits per use in double precision and
 * wraps to the period of each pattern.
 *
 * @param world The world
 * @param out Receives X, Y and Z
 */
void box_render_origin(
    const ecs_world_t *world,
    double out[3]);

/** Place a world record at a world position: its cell, the corner of the cell nearest to the
 * position, and its translation relative to that corner, marking it a world record. The rows of
 * the axes are kept.
 *
 * @param out The record
 * @param position World position of the record
 */
void box_render_transform_place(
    box_render_transform_t *out,
    const dvec3 position);

/** Write the world record of a world transform with an instance scale.
 *
 * @param out The record
 * @param t The world transform
 * @param scale Scale of the axes, NULL for none
 */
void box_render_transform_world(
    box_render_transform_t *out,
    const WorldTransform *t,
    const vec3 scale);

/** Get the world position of the translation of a record: its cell plus its translation for a
 * world record, its translation for another one.
 *
 * @param t The record
 * @param out Receives the position
 */
void box_render_transform_position(
    const box_render_transform_t *t,
    dvec3 out);

/** Get the translation of a record relative to an origin: that of a world record minus the
 * origin, subtracted in f64, that of another record as it is.
 *
 * @param t The record
 * @param origin The origin, NULL for the origin of the world
 * @param out Receives the translation
 */
void box_render_transform_offset(
    const box_render_transform_t *t,
    const double *origin,
    vec3 out);

/** Get the matrix of a record relative to an origin: the translation of a world record minus
 * the origin, the matrix of another record as it is.
 *
 * @param t The record
 * @param origin The origin, NULL for the origin of the world
 * @param out Receives the matrix
 */
void box_render_transform_mat4(
    const box_render_transform_t *t,
    const double *origin,
    mat4 out);

/** Write the world record of a matrix relative to an origin.
 *
 * @param out The record
 * @param m The matrix, its last row 0 0 0 1
 * @param origin The origin the matrix is relative to, NULL for the origin of the world
 */
void box_render_transform_from_mat4(
    box_render_transform_t *out,
    const mat4 m,
    const double *origin);

/** Register the singleton of the render origin.
 *
 * @param world The world
 */
void box_render_origin_import(
    ecs_world_t *world);

/** Get the offset a MappingWorld projection (and a MappingFrame one without a frame) adds to the
 * projected local position of a fragment for the absolute position.
 *
 * The origin over the size times the TextureTransform scale, as mapping_object of material.wgsl
 * makes it, (x * su, y * sv, z * su, x * sv), each wrapped to [0, 1). 0 at an origin of 0.
 *
 * @param origin The render origin
 * @param size TextureMapping.size, 1 when it is not above 0 and finite
 * @param scale_u TextureTransform.scale_x
 * @param scale_v TextureTransform.scale_y
 * @param out Receives the four components
 */
void box_render_origin_mapping(
    const double origin[3],
    float size,
    float scale_u,
    float scale_v,
    float out[4]);

/** Get the whole repeats that box_render_origin_mapping wraps away, modulo a period, for a
 * pattern that repeats over that many repeats of the texture: the four components in eight
 * bits each, the first in the lowest.
 *
 * @param origin The render origin
 * @param size TextureMapping.size, 1 when it is not above 0 and finite
 * @param scale_u TextureTransform.scale_x
 * @param scale_v TextureTransform.scale_y
 * @param period Repeats of the pattern, 1 to 256
 * @return The packed whole repeats
 */
uint32_t box_render_origin_repeats(
    const double origin[3],
    float size,
    float scale_u,
    float scale_v,
    int32_t period);

/** Repeats the projection of the render origin of a Water record wraps to in the shaders
 * (WATER_ORIGIN_PERIOD of material.wgsl): foam UVs scaled by Water.foam_scale and a rotated 1.63
 * (0.8, 0.6) stay whole repeats over this many for foam scales of a few binary decimals */
#define BOX_RENDER_WATER_ORIGIN_PERIOD (5000.0)

/** State of the star field extract */
typedef struct box_render_stars_t box_render_stars_t;

/** Radius in pixels below which a star is drawn as a point, its energy spread with a tent filter
 * over the at most two by two pixels nearest its center */
#define BOX_RENDER_STAR_MIN_RADIUS (0.5f)

/** A star of a star field as etc/shaders/star_field.wgsl generates it */
typedef struct box_render_star_t {
    float direction[3];     /**< Unit world direction toward the star */
    float relative;         /**< Relative brightness, u^falloff, 0 to 1 */
    float temperature;      /**< Temperature in kelvin */
    float radius;           /**< Radius of its disc in pixels, size * sqrt(relative) */
    float drawn;            /**< Radius of the disc it is drawn with, radius, or 0 for a point
                             *   when radius is below BOX_RENDER_STAR_MIN_RADIUS */
    float peak;             /**< Emission at the center of a disc of radius r, brightness * r^2
                             *   / (r^2 + 1/12): with its pixel ramp it keeps brightness * pi *
                             *   r^2; of a point, that energy in the pixel it is centered on */
    float color[3];         /**< Linear color, the brightest channel 1 */
} box_render_star_t;

/** Fill the frustum of a view from the camera it culls with, once its camera, its view matrix
 * and its frozen camera are set.
 *
 * A camera that follows the aspect of its surface gets a wide aspect of 4, an orthographic one
 * sized by its surface only its near and far planes, so a shape the view may see is never left
 * out.
 *
 * @param v The view
 */
void box_render_view_frustum(
    box_render_view_t *v);

/** Check whether a sphere or a box may be in a frustum: whether it is on the inner side of
 * every plane, by the radius of the sphere or the extent of the box along the normal.
 *
 * @param f The frustum
 * @param center World center of the shape
 * @param radius Radius of the sphere, used without axes
 * @param axes Unit axes of the box, NULL for a sphere
 * @param extent Half size of the box along its axes, used with axes
 * @return Whether the shape is not entirely outside a plane of the frustum
 */
bool box_render_frustum_sees(
    const box_render_frustum_t *f,
    const float *center,
    float radius,
    const vec4 *axes,
    const float *extent);

/** Check whether a sphere may reach into the frustum of a view (box_render_view_frustum).
 *
 * @param v The view
 * @param center World center of the sphere
 * @param radius Radius of the sphere
 * @return Whether the sphere is not entirely outside a plane of the frustum
 */
bool box_render_view_sees(
    const box_render_view_t *v,
    const float *center,
    float radius);

/** A reflection plane a view may render, for box_render_planar_select */
typedef struct box_render_planar_plane_t {
    float plane[4];         /**< Unit normal and minus its dot with a point of the plane,
                             *   positive on the front side */
} box_render_planar_plane_t;

/** Register the system that appends the heights of the terrain tiles that draw to the packet,
 * which the backend copies into the surface assets of their grid mesh (gpu_draw.c).
 *
 * @param world The world
 */
void box_render_terrain_init(
    ecs_world_t *world);

/** Get the instance of the shape of an entity in the instance pages.
 *
 * @param world The world
 * @param e The entity
 * @param page Receives the handle of the transform stream of its page
 * @param slot Receives its slot in the page
 * @return Whether the entity is drawn in a batch
 */
bool box_render_draws_instance(
    const ecs_world_t *world,
    ecs_entity_t e,
    uint32_t *page,
    uint32_t *slot);

/** Get the transform of the instance of the shape of an entity as its instance page holds it.
 *
 * @param world The world
 * @param e The entity
 * @param rows Receives the three rows of its model matrix (box_render_transform_t)
 * @return Whether the entity is drawn in a batch
 */
bool box_render_draws_instance_transform(
    const ecs_world_t *world,
    ecs_entity_t e,
    vec4 *rows);

/** Relative change of the color of the sun or moon, against its brightest channel, above
 * which the environment of an atmosphere is rendered again */
#define BOX_RENDER_ATMOS_ENV_COLOR (0.02f)

/** Smallest ramp of the coverage remap of a CloudLayer, which makes a softness of 0 a step at
 * the threshold, COOKIE_MIN_RAMP of the cookie remap */
#define BOX_RENDER_CLOUD_MIN_RAMP (1e-5f)

/** Fraction of the size of a CloudLayer its offset moves before the environment of its
 * Atmosphere is rendered again */
#define BOX_RENDER_CLOUD_ENV_MOVE (1.0f / 64.0f)

/** Copy the transmittance or the multi scattering LUT of an atmosphere into memory, waiting for
 * the copy.
 *
 * Only call this when the main thread renders, after box_render_sync, as
 * box_render_gpu_read_buffer.
 *
 * @param world The world
 * @param handle Handle of the BOX_RENDER_ATMOSPHERE
 * @param lut BOX_RENDER_ATMOS_TRANSMITTANCE or BOX_RENDER_ATMOS_MULTI
 * @param out Receives the linear RGBA texels row by row, four floats each
 * @param count Floats out holds
 * @return Whether the LUTs exist, were built and the texels were copied
 */
bool box_render_gpu_read_atmosphere(
    ecs_world_t *world,
    uint32_t handle,
    box_render_atmos_pass_t lut,
    float *out,
    int32_t count);

/** Resolve the levels of detail of a view: levels is clamped to BOX_LOD_LEVELS_MAX, a single
 * level is none (levels 0), distances[0] and negative or non-finite distances are 0, each is at
 * least the one before it and the distances past the levels are 0.
 *
 * @param settings The settings of a view
 * @param out Receives the resolved settings
 */
void box_render_lod_settings(
    const LodSettings *settings,
    LodSettings *out);

/** A cascade fitted to a slice of the view frustum */
typedef struct box_render_cascade_t {
    mat4 matrix;            /**< World to shadow clip space, reversed Z: 1 nearest the light */
    float texel;            /**< World size of a texel of the cascade */
    float depth_range;      /**< World distance the depth of the cascade spans */
} box_render_cascade_t;

/** A light that asks for a tile of a shadow atlas */
typedef struct box_render_shadow_request_t {
    ecs_entity_t light;     /**< Entity of the light, which breaks ties */
    int32_t size;           /**< Tile edge it asks for, a power of two */
    float distance;         /**< Distance from the nearest camera to its range sphere, 0 inside */
} box_render_shadow_request_t;

/** A request as the allocation orders it */
typedef struct box_render_shadow_order_t {
    ecs_entity_t light;     /**< Entity of the light */
    float distance;         /**< Distance of the request */
    int32_t size;           /**< Tile edge asked for, then the edge allocated */
    int32_t index;          /**< Index of the request */
} box_render_shadow_order_t;

/** Where a light got its tile */
typedef struct box_render_shadow_place_t {
    int32_t size;           /**< Edge of the tile in texels, 0 for no tile */
    int32_t x;              /**< Left column of the tile in the atlas */
    int32_t y;              /**< Top row of the tile in the atlas */
} box_render_shadow_place_t;

/** A region a shadow caster covered or covers after a change: it moved, was added or removed,
 * changed mesh, scale or surface, started or stopped casting, or, alpha tested, changed what its
 * alpha test reads: its alpha, the cutoff or UV transform of its material or its albedo image */
typedef struct box_render_shadow_region_t {
    ecs_entity_t scene;     /**< Scene root of the caster, 0 for the default scene */
    float min[3];           /**< Minimum corner of its world bounds */
    float max[3];           /**< Maximum corner of its world bounds */
} box_render_shadow_region_t;

/** Make the draw extract follow Texture: the slice records of the 2D shapes whose image is a
 * Texture check its size again when it changes. Called by box.texture.
 *
 * @param world The world
 */
void box_render_texture_observers(
    ecs_world_t *world);

/** Make the draw extract follow PlanetAtmosphere: a mesh shape whose nearest PlanetAtmosphere
 * at or above it changes, by an added or removed PlanetAtmosphere or by a new parent, takes the
 * planet light slot of the new one in its batch key. Called by box.atmosphere.
 *
 * @param world The world
 */
void box_render_planet_observers(
    ecs_world_t *world);

/** Get the planet light slot the mesh shapes at or below a PlanetAtmosphere entity reference in
 * their shading, which the planet light of the entity in the packet carries.
 *
 * A slot is taken by the first mesh shape the draw extract keys under the entity in a scene
 * with Scene.planet_light, the lowest free one, and given back when the entity loses its
 * PlanetAtmosphere.
 *
 * @param world The world
 * @param planet The entity with the PlanetAtmosphere
 * @return The slot, 1 to BOX_RENDER_PLANET_LIGHT_MAX - 1, 0 for none
 */
uint32_t box_render_planet_light_slot(
    const ecs_world_t *world,
    ecs_entity_t planet);

/** Get the regions the shadow casters of a world covered before and after their changes since
 * the light extract last took them, recorded on the main thread by the draw extract.
 *
 * The caller clears the vector once it tested the regions against the tiles.
 *
 * @param world The world
 * @return box_render_shadow_region_t, NULL without the draw extract
 */
ecs_vec_t* box_render_draws_shadow_regions(
    const ecs_world_t *world);

/** Set whether the draw extract of a world records the regions of changed shadow casters: while
 * a scene has a shadow atlas tile to keep. A tile that appears renders anyway.
 *
 * @param world The world
 * @param record Whether to record them
 */
void box_render_draws_shadow_record(
    const ecs_world_t *world,
    bool record);

/** Check whether the draw extract of this frame found shadow casters with a WindSway in a
 * scene while the wind blows, whose shadow cascades then render every frame.
 *
 * @param world The world
 * @param scene The scene, 0 for the default scene
 * @return Whether the scene has swaying casters
 */
bool box_render_draws_swaying(
    const ecs_world_t *world,
    ecs_entity_t scene);

/** A probe of the volume of a scene */
typedef struct box_render_probe_t {
    vec3 position;          /**< World position of the probe */
    bool valid;             /**< A static surface can use the probe, so views sample it */
} box_render_probe_t;

/** Texture array layers the reflection probe slots assume while no device reports its limit,
 * the WebGPU default of maxTextureArrayLayers */
#define BOX_RENDER_REFLECT_LAYERS (256)

/** A resident reflection probe as the reflection probe buffer of its scene holds it.
 *
 * The buffer lists the resident probes of a scene in blend order: higher priority first, then
 * the smaller influence box, the scene probe last. The boxes are centered on center and
 * oriented by axes.
 */
typedef struct box_render_reflection_probe_t {
    float center[3];        /**< World center of the influence and projection boxes */
    float blend;            /**< Distance inside the influence box over which it fades out */
    float axes[3][4];       /**< World directions of the local x, y and z axes, unit length, w
                             *   unused */
    float extent[3];        /**< Half size of the influence box */
    int32_t priority;       /**< ReflectionProbe.priority, INT32_MIN for the scene probe */
    float projection[3];    /**< Half size of the projection box, zero for no box projection */
    uint32_t slot;          /**< Cubemap slot of the probe */
    float capture[3];       /**< World capture point */
    uint32_t scene;         /**< 1 for the scene probe, 0 for a ReflectionProbe */
    uint32_t ready;         /**< 1 when views can sample the slot: its capture was reported or
                             *   runs before the targets of this packet */
    uint32_t previous;      /**< Slot of the previous capture of the scene probe that fades out
                             *   after it followed the focus, valid while fade is above 0 */
    float fade;             /**< Weight of the previous capture, 1 to 0, 0 for none */
    uint32_t local;         /**< 1 when the cubemap of the slot looks along axes, as for a probe
                             *   a mover carries, 0 along the world axes */
} box_render_reflection_probe_t;

/** Texels along each edge of the Tony McMapface LUT */
#define BOX_RENDER_TONY_SIZE (48)

/** Texels of the Tony McMapface LUT */
#define BOX_RENDER_TONY_TEXELS (BOX_RENDER_TONY_SIZE * BOX_RENDER_TONY_SIZE * BOX_RENDER_TONY_SIZE)

/** File of the Tony McMapface LUT, found like a shader file */
#define BOX_RENDER_TONY_PATH "etc/luts/tony_mc_mapface.dds"

/** A one-off render of a camera into an offscreen image that is written as a PNG file.
 *
 * The camera is an entity read when the frame is extracted, or, when camera is 0, the
 * settings, transform and scene in the description.
 *
 * A camera that a view renders is captured as its first view renders it, effects included
 * (exposure and temporal bloom start fresh). Other cameras render lit, without shadows or
 * effects, with the default culling.
 */
typedef struct box_render_capture_desc_t {
    ecs_entity_t camera;        /**< Entity with Camera, 0 to use the fields below */
    Camera camera_data;         /**< Settings of the camera when camera is 0 */
    mat4 transform;             /**< World transform of the camera when camera is 0 */
    ecs_entity_t scene;         /**< Scene root drawn when camera is 0, 0 for the default scene */
    ClearSettings clear;        /**< Clear of the image, opaque black when not enabled */
    int32_t width;              /**< Width of the image in pixels */
    int32_t height;             /**< Height of the image in pixels */
    const char *path;           /**< PNG file, copied */
} box_render_capture_desc_t;

/** Register the capture queue and the system that adds the captures to the packet.
 *
 * @param world The world
 */
void box_render_captures_init(
    ecs_world_t *world);

/** Register the impostor bakes: the hooks of Impostor and the system that adds the views of
 * the bakes to the packet, after the captures.
 *
 * @param world The world
 */
void box_render_impostors_init(
    ecs_world_t *world);

/** Get the texture handle of an atlas of the last complete bake of an impostor, which every
 * instance of its prefab samples.
 *
 * @param world The world
 * @param impostor Entity with Impostor
 * @param channel The atlas
 * @return The handle, 0 while the impostor has no complete bake
 */
uint32_t box_render_impostor_atlas(
    const ecs_world_t *world,
    ecs_entity_t impostor,
    ImpostorChannel channel);

/** Ask for a capture in the next extracted frame.
 *
 * The image is written on the thread that renders the packet of that frame, through a
 * temporary offscreen target; the world switches to the GPU backend unless it was given one.
 *
 * @param world The world
 * @param desc The capture
 * @return 0 when the capture was queued, -1 when the description is invalid
 */
int box_render_capture(
    ecs_world_t *world,
    const box_render_capture_desc_t *desc);

/** Initialize the vectors of a packet.
 *
 * @param p The packet
 */
void box_render_packet_init(
    box_render_packet_t *p);

/** Free the storage of a packet.
 *
 * @param p The packet
 */
void box_render_packet_fini(
    box_render_packet_t *p);

/** Empty a packet and keep its storage, except a data block above BOX_RENDER_DATA_KEEP that
 * the frames used little of for BOX_RENDER_DATA_TRIM_RESETS resets in a row, which shrinks to
 * the largest of those frames.
 *
 * @param p The packet
 */
void box_render_packet_reset(
    box_render_packet_t *p);

/** Copy the contents of a packet into another one, reusing its storage.
 *
 * @param dst The destination packet
 * @param src The source packet
 */
void box_render_packet_copy(
    box_render_packet_t *dst,
    const box_render_packet_t *src);

/** Append a transition record to a packet.
 *
 * @param p The packet
 * @param op What the record does
 * @param node The node id
 * @return The record, zeroed but for op and node
 */
box_render_transition_record_t* box_render_packet_transition(
    box_render_packet_t *p,
    box_render_transition_op_t op,
    uint32_t node);

/** Get the packet of the current frame, acquiring it on first use in the frame.
 *
 * Only call this from the main thread during the RenderExtract phase. It waits when every
 * packet is in flight.
 *
 * @param world The world
 * @return The packet
 */
box_render_packet_t* box_render_packet(
    ecs_world_t *world);

/** Get the BOX_RENDER_FEATURE_* features of a scene from its Scene: its lighting features and
 * the material features of its Extended mesh shaders (SceneShaderFeatures).
 *
 * @param world The world
 * @param scene The scene root, 0 for the default scene, whose features are the Scene singleton
 * @return The features, 0 without a Scene
 */
uint32_t box_render_scene_features(
    const ecs_world_t *world,
    ecs_entity_t scene);

/** Get the BOX_RENDER_FEATURE_* features of the terrain shader of a scene: its lighting and
 * planet light features and the texture_blend, triplanar and texture_layers of its Terrain
 * shader features (SceneShaderFeatures).
 *
 * @param world The world
 * @param scene The scene root, 0 for the default scene, whose features are the Scene singleton
 * @return The features, 0 without a Scene
 */
uint32_t box_render_terrain_features(
    const ecs_world_t *world,
    ecs_entity_t scene);

/** A pool of backend handles of one kind: released handles are taken again before new ones */
typedef struct box_render_handles_t {
    ecs_vec_t free;         /**< uint32_t, released handles */
    uint32_t next;          /**< Handle given out next while none is released */
} box_render_handles_t;

/** Initialize a pool of handles.
 *
 * @param h The pool
 * @param first First handle it gives out
 */
void box_render_handles_init(
    box_render_handles_t *h,
    uint32_t first);

/** Free the storage of a pool of handles.
 *
 * @param h The pool
 */
void box_render_handles_fini(
    box_render_handles_t *h);

/** Take a handle from a pool, a released one first.
 *
 * @param h The pool
 * @return The handle
 */
uint32_t box_render_handles_take(
    box_render_handles_t *h);

/** Give a handle back to its pool.
 *
 * @param h The pool
 * @param handle The handle, no longer used
 */
void box_render_handles_release(
    box_render_handles_t *h,
    uint32_t handle);

/** Initialize a view of a packet with the settings of its View, or with the defaults of a view
 * without one: culling by frustum and size, the features of its scene and no debug drawing.
 *
 * The camera, its transforms and the target are left zero for the caller.
 *
 * @param world The world
 * @param v The view, all of which is overwritten
 * @param e The entity with the View, 0 for none
 * @param view The View of e, NULL for none
 * @param scene The scene the view draws
 */
void box_render_view_init(
    const ecs_world_t *world,
    box_render_view_t *v,
    ecs_entity_t e,
    const View *view,
    ecs_entity_t scene);

/** Append a view to a packet.
 *
 * @param p The packet
 * @return The zeroed view
 */
box_render_view_t* box_render_packet_view(
    box_render_packet_t *p);

/** Append a batch to a packet.
 *
 * @param p The packet
 * @return The zeroed batch
 */
box_render_batch_t* box_render_packet_batch(
    box_render_packet_t *p);

/** Record the engine shaders a batch of a packet runs: its pipeline, its layers module with
 * texture layers, the cluster, shadow and cull shaders with a mesh shader, the cull shader for 2D
 * shapes and the transmission blur when it is transmissive.
 *
 * @param p The packet
 * @param b The batch, filled
 */
void box_render_packet_batch_use(
    box_render_packet_t *p,
    const box_render_batch_t *b);

/** Record the engine shaders a view of a packet runs by its scene features and debug settings:
 * the extended mesh shader for a material feature, the layers modules for TextureLayers, and
 * the debug shaders it enables.
 *
 * @param p The packet
 * @param v The view, filled
 */
void box_render_packet_view_use(
    box_render_packet_t *p,
    const box_render_view_t *v);

/** Append a target to a packet.
 *
 * @param p The packet
 * @param handle Handle of the target
 * @param capture PNG file the frame of the target is written to, NULL for none
 * @return The target, with a zero clear color
 */
box_render_target_t* box_render_packet_target(
    box_render_packet_t *p,
    uint32_t handle,
    const char *capture);

/** Append an upload to a packet.
 *
 * @param p The packet
 * @param buffer Handle of the destination buffer
 * @param offset Byte offset in the destination buffer
 * @param size Bytes to write
 * @return Where the caller writes the bytes, valid until the next append to the packet
 */
void* box_render_packet_upload(
    box_render_packet_t *p,
    uint32_t buffer,
    uint32_t offset,
    uint32_t size);

/** Append a scatter to a packet.
 *
 * @param p The packet
 * @return The zeroed scatter
 */
box_render_scatter_t* box_render_packet_scatter(
    box_render_packet_t *p);

/** Append a placement of a mover page to a packet.
 *
 * @param p The packet
 * @return The zeroed placement
 */
box_render_compose_t* box_render_packet_compose(
    box_render_packet_t *p);

/** Append a GPU copy between buffers to a packet.
 *
 * @param p The packet
 * @return The zeroed copy
 */
box_render_copy_t* box_render_packet_buffer_copy(
    box_render_packet_t *p);

/** Append a resource change to a packet.
 *
 * @param p The packet
 * @param kind Kind of object
 * @param op What happens to it
 * @param handle Handle of the object
 * @param size Bytes of the description, 0 for none
 * @return Where the caller writes the description, valid until the next append, or NULL
 */
void* box_render_packet_resource(
    box_render_packet_t *p,
    box_render_resource_kind_t kind,
    box_render_resource_op_t op,
    uint32_t handle,
    uint32_t size);

/** Reserve an aligned block of bytes in the data of a packet.
 *
 * The block moves when more data is reserved; keep the offset, not the pointer.
 *
 * @param p The packet
 * @param size Bytes to reserve
 * @param offset_out Receives the data offset of the block
 * @return The block, NULL when size is 0
 */
void* box_render_packet_reserve(
    box_render_packet_t *p,
    uint32_t size,
    uint32_t *offset_out);

/** Get the bytes an upload or a resource change points to.
 *
 * @param p The packet
 * @param offset The data offset of the upload or the resource change
 * @return The bytes
 */
const void* box_render_packet_data(
    const box_render_packet_t *p,
    uint32_t offset);

/** Replace the backend, after the packets in flight rendered with the current one.
 *
 * The current backend runs its fini and is freed; the new one runs init before its first
 * packet. Renderer modules call this when they are imported.
 *
 * @param world The world
 * @param backend The backend, copied
 */
void box_render_set_backend(
    ecs_world_t *world,
    const box_render_backend_t *backend);

/** Hold or release the packets on their way to the backend.
 *
 * A held ring still accepts packets until all of them are in flight. Shutting down renders
 * the packets in flight even while they are held.
 *
 * @param world The world
 * @param paused Whether the backend stops receiving packets
 */
void box_render_pause(
    ecs_world_t *world,
    bool paused);

/** Wait until the backend rendered every submitted packet, also while the ring is held, and
 * flushed it, so every capture of those packets is written, and bring RenderStatus up to date.
 *
 * @param world The world
 */
void box_render_sync(
    ecs_world_t *world);

/** Create a packet ring with an empty backend that drops every packet.
 *
 * @return The ring, freed by box_render_ring_free
 */
box_render_ring_t* box_render_ring_new(void);

/** Stop the consumer after it rendered every packet in flight and free the ring.
 *
 * @param ring The ring
 */
void box_render_ring_free(
    box_render_ring_t *ring);

/** Change the settings of a ring, applied before the next packet is acquired.
 *
 * @param ring The ring
 * @param settings The settings
 */
void box_render_ring_configure(
    box_render_ring_t *ring,
    const RenderSettings *settings);

/** Take the next free packet, waiting while every packet is in flight.
 *
 * @param ring The ring
 * @return The empty packet
 */
box_render_packet_t* box_render_ring_acquire(
    box_render_ring_t *ring);

/** Get the packet that was acquired and not yet submitted.
 *
 * @param ring The ring
 * @return The packet, or NULL when none is acquired
 */
box_render_packet_t* box_render_ring_current(
    box_render_ring_t *ring);

/** Hand the acquired packet to the consumer, or render it when the main thread renders.
 *
 * @param ring The ring
 */
void box_render_ring_submit(
    box_render_ring_t *ring);

/** Replace the backend of a ring.
 *
 * @param ring The ring
 * @param backend The backend, copied
 */
void box_render_ring_set_backend(
    box_render_ring_t *ring,
    const box_render_backend_t *backend);

/** Get the backend of a ring.
 *
 * @param ring The ring
 * @return The backend
 */
const box_render_backend_t* box_render_ring_backend(
    const box_render_ring_t *ring);

/** Check whether a ring still has the empty backend it was created with.
 *
 * @param ring The ring
 * @return Whether no backend was set
 */
bool box_render_ring_is_default(
    const box_render_ring_t *ring);

/** Hold or release the packets of a ring.
 *
 * @param ring The ring
 * @param paused Whether the consumer stops taking packets
 */
void box_render_ring_pause(
    box_render_ring_t *ring,
    bool paused);

/** Wait until every submitted packet of a ring was rendered.
 *
 * @param ring The ring
 */
void box_render_ring_sync(
    box_render_ring_t *ring);

/** Read the counters of a ring.
 *
 * @param ring The ring
 * @param status The counters
 */
void box_render_ring_status(
    box_render_ring_t *ring,
    RenderStatus *status);

/** Read the seconds the consumer of a ring rendered and, within that, waited on the GPU: for
 * the window image, for the oldest frame in flight and for reads of GPU results.
 *
 * @param ring The ring
 * @param busy Receives the seconds rendering that were not a wait on the GPU
 * @param wait Receives the seconds waiting on the GPU
 */
void box_render_ring_load(
    box_render_ring_t *ring,
    double *busy,
    double *wait);

/** Read the seconds the renderer of a world rendered and waited on the GPU, as
 * box_render_ring_load does for its ring.
 *
 * @param world The world
 * @param busy Receives the seconds rendering that were not a wait on the GPU, 0 without a ring
 * @param wait Receives the seconds waiting on the GPU, 0 without a ring
 * @return Whether the world has a ring
 */
bool box_render_load(
    const ecs_world_t *world,
    double *busy,
    double *wait);

/** Kind of a field of a transitionable component */
typedef enum box_render_transition_kind_t {
    BOX_RENDER_TRANSITION_F32 = 0,  /**< float, interpolated linearly */
    BOX_RENDER_TRANSITION_U8,       /**< uint8_t, interpolated in float and rounded */
    BOX_RENDER_TRANSITION_F64       /**< double, interpolated linearly in double */
} box_render_transition_kind_t;

/** A field of a transitionable component */
typedef struct box_render_transition_field_t {
    uint16_t offset;                /**< Byte offset in the component */
    uint16_t kind;                  /**< box_render_transition_kind_t */
} box_render_transition_field_t;

/** The extract keeps the per field range of the targets of a component: Position, Rotation
 * and Scale, whose range bounds the world matrices a node renders with, BoxShadow and lights */
#define BOX_RENDER_TRANSITION_RANGED (1u << 0)

/** The component is a value of a slot of the material table */
#define BOX_RENDER_TRANSITION_TABLE (1u << 1)

/** The component is a material lobe that keeps a shape on the extended mesh shader while it
 * leaves (box_render_transitions_leaving): Sheen, ClearCoat, SpecularAnisotropy,
 * DiffuseTransmission, Fresnel and Distortion */
#define BOX_RENDER_TRANSITION_LOBE (1u << 2)

/** The description of a transitionable component, the one place that lists what each
 * component is to the extract and the resolver */
typedef struct box_render_transition_layout_t {
    const ecs_entity_t *id;         /**< The component id */
    uint32_t flags;                 /**< BOX_RENDER_TRANSITION_RANGED, _TABLE and _LOBE */
    int32_t material;               /**< Offset of its value in box_draw_transition_material_t,
                                     *   -1 for a component a material does not have */
    int32_t size;                   /**< Size of the component, at most
                                     *   BOX_RENDER_TRANSITION_VALUE */
    int32_t count;                  /**< Fields */
    box_render_transition_field_t fields[BOX_RENDER_TRANSITION_FIELDS]; /**< The fields */
} box_render_transition_layout_t;

/** Transition of one component of a node on the render thread */
typedef struct box_render_transition_value_t {
    TimingFunction timing_function; /**< Curve */
    TransitionBezier bezier;        /**< Handles of a CubicBezier */
    float delay;                    /**< Seconds the value holds still after the start */
    float duration;                 /**< Seconds from the end of the delay to the target */
    double start;                   /**< World time of the start */
    uint8_t from[BOX_RENDER_TRANSITION_VALUE];    /**< Value at the start */
    uint8_t current[BOX_RENDER_TRANSITION_VALUE]; /**< Value at the time of the last packet */
    uint8_t target[BOX_RENDER_TRANSITION_VALUE];  /**< Value at the end */
} box_render_transition_value_t;

/** A transition node on the render thread, one per entity with Transition */
typedef struct box_render_transition_node_t {
    bool alive;                     /**< A create record made it and no destroy dropped it */
    bool listed;                    /**< The node is in the active list */
    uint32_t present;               /**< 1 << component per component a record set, the
                                     *   components of values */
    uint32_t running;               /**< 1 << component per value whose transition runs */
    int64_t posed;                  /**< Frame of the packet whose pose record set world, so
                                     *   a slot or child of a node without one is skipped */
    mat4 world;                     /**< Rendered world matrix of the node in that packet */
    int64_t faded;                  /**< Frame of the packet whose fade record set the tints
                                     *   and alphas below, so a slot or child of a node without
                                     *   one is skipped */
    float above_add[3];             /**< Composed tints of the ancestors of the node, rendered:
                                     *   the color c becomes c * above_keep + above_add */
    float above_keep;               /**< See above_add */
    float above_alpha;              /**< Product of the rendered opacities of the ancestors */
    float fade_add[3];              /**< Composed tints of the node and its ancestors, rendered,
                                     *   what its descendants inherit */
    float fade_keep;                /**< See fade_add */
    float fade_alpha;               /**< Product of the rendered opacities of the node and its
                                     *   ancestors */
    box_render_transition_value_t *values; /**< A value per bit of present, in the order of
                                     *   box_render_transition_component_t */
    int32_t capacity;               /**< Values the storage of values holds, kept when the node
                                     *   is reset so a reused node does not allocate */
} box_render_transition_node_t;

/** Transition resolver state of the consumer of the packets, not backend state, so it survives
 * a device loss and a new backend */
typedef struct box_render_transition_table_t {
    ecs_vec_t nodes;                /**< box_render_transition_node_t by node id, 0 unused */
    ecs_vec_t active;               /**< uint32_t ids of the nodes with a running transition,
                                     *   its size at least the count of nodes */
} box_render_transition_table_t;

/** Game thread state of the transition extract */
typedef struct box_render_transitions_t box_render_transitions_t;

/** Private tag of the entities a transform transition moves in this frame: an entity with an
 * active transition of Position, Rotation or Scale and its drawn descendants. It keys their
 * slots as dynamic_transform and out of the bakes; the transition extract adds and removes it.
 */
extern ECS_TAG_DECLARE(TransitionTransform);

/** Private tag of the drawn entities whose shading an active transition patches in this
 * frame: the 2D shapes and texts of a material transition, and every drawn shape or text at or
 * below an entity with an active Tint or Opacity transition.
 *
 * It keys their slots as dynamic_material and out of the bakes; the transition extract adds and
 * removes it. A mesh shape of a material transition alone reads the patched material table. */
extern ECS_TAG_DECLARE(TransitionMaterial);

/** Private tag of the drawn entities at or below an entity with an active Opacity transition.
 *
 * Their key is computed as if their alpha were below 1 (box_draws_blend), so they draw in a
 * blended batch and cast no shadow while the transition runs; the transition extract adds and
 * removes it, which rekeys them to the batch of their target at the end. */
extern ECS_TAG_DECLARE(TransitionOpacity);

/** Private tag of the drawn entities whose BoxShadow has an active transition in this frame.
 *
 * It keys the slot of their shadow as dynamic_transform and dynamic_material, and keeps it while
 * the target shadow box has no area; the transition extract adds and removes it, which rekeys
 * the shadow to its static batch at the end. The slot of the shape keeps its key. */
extern ECS_TAG_DECLARE(TransitionBoxShadow);

/** Singleton that owns the state of the transition extract, set by
 * box_render_transitions_init */
typedef struct RenderTransitionState {
    box_render_transitions_t *state; /**< The state */
} RenderTransitionState;

/** Component id of RenderTransitionState */
extern ECS_COMPONENT_DECLARE(RenderTransitionState);

/** A light the transition extract found in this frame whose PointLight or SpotLight runs or
 * leaves, or whose Rgb runs: the light extract keeps it lit and sends a light record for it */
typedef struct box_render_light_transition_t {
    ecs_entity_t entity;    /**< The light entity */
    int32_t kind;           /**< 0 for a directional, 1 for a point and 2 for a spot light */
    bool leaving;           /**< The entity no longer has its light, which renders its way to
                             *   the neutral value of on_remove */
    uint32_t node;          /**< Node whose PointLight or SpotLight the light renders, 0 when
                             *   it renders its target */
    uint32_t rgb_node;      /**< Node whose Rgb the light renders, 0 for its target */
    float range;            /**< Largest range the light can render in this frame: its target
                             *   and the range of the targets since its node was last idle */
    float outer;            /**< Largest outer angle of a spot light, the same way */
    uint8_t value[BOX_RENDER_TRANSITION_VALUE]; /**< Target light, packed: the PointLight or
                             *   SpotLight, of a leaving light the neutral value it renders its
                             *   way to, the DirectionalLight intensity in the first float */
    Rgb rgb;                /**< Target Rgb, white without one */
    bool has_rgb;           /**< The light has an Rgb, owned or inherited */
} box_render_light_transition_t;

/** Get the transition resolver table of a ring, used by the consumer of its packets.
 *
 * @param ring The ring
 * @return The table
 */
box_render_transition_table_t* box_render_ring_transitions(
    box_render_ring_t *ring);

#endif
