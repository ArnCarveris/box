/**
 * @file render/bake.h
 * @brief State of the bake extract shared by bake.c and bake_change.c, and the lights the light
 * extract (lights.c) collects for the captures.
 */

#ifndef BOX_RENDER_BAKE_H
#define BOX_RENDER_BAKE_H

#include "probe_scenes.h"
#include "packet_light.h"
#include "packet_probe.h"
#include "../geometry/mesh_cache.h"

/** A probe of the volume of a scene */
typedef struct box_render_probe_t {
    vec3 position;          /**< World position of the probe */
    bool valid;             /**< A static surface can use the probe, so views sample it */
} box_render_probe_t;

/** Bounces a bake may have at most, as the range of Godot's LightmapGI */
#define BOX_BAKE_BOUNCES_MAX (16)

/** Passes of a bake at most, the first one and one per bounce */
#define BOX_BAKE_PASSES_MAX (BOX_BAKE_BOUNCES_MAX + 1)

/** A probe in a packet whose capture the backend has not reported yet */
typedef struct box_bake_flight_t {
    uint32_t probe;         /**< Index of the probe */
    int32_t pass;           /**< Pass of the capture */
    int32_t packet;         /**< Number of the packet, as RenderStatus.submitted after it */
} box_bake_flight_t;

/** The bounds a shape had before a change, taken when the change happened */
typedef struct box_bake_change_t {
    ecs_entity_t entity;    /**< The shape */
    int32_t seq;            /**< Order of the record among the changes since the last extract */
    ecs_entity_t scene;     /**< Scene of the old bounds */
    ecs_entity_t owner;     /**< Sector or portal that owned the shape (box_sector_owner), 0 for
                             *   the outdoors */
    bool old;               /**< The shape had bounds in a scene before the change */
    bool geometry;          /**< The change can move, add or remove surfaces, not only their look */
    vec3 min;               /**< Minimum corner of the old bounds */
    vec3 max;               /**< Maximum corner of the old bounds */
} box_bake_change_t;

/** A region of a scene a static shape covered before or after a change */
typedef struct box_bake_region_t {
    ecs_entity_t scene;     /**< Scene of the region */
    ecs_entity_t owner;     /**< Sector or portal that owned the shape, 0 for the outdoors */
    bool geometry;          /**< Surfaces of the region moved, came or went */
    vec3 min;               /**< Minimum corner of the region */
    vec3 max;               /**< Maximum corner of the region */
} box_bake_region_t;

/** Lights of a scene in a frame, each with its entity and bake mode */
typedef struct box_bake_light_set_t {
    int32_t count;          /**< Lights */
    const box_render_light_t *lights; /**< The lights, directional first */
    const ecs_entity_t *entities; /**< The entity of each of them */
    const uint8_t *modes;   /**< The LightBakeMode of each of them */
} box_bake_light_set_t;

/** How far a directional light may drift from the state the probes were baked with before
 * it counts as a change, from LightBake or ReflectionBake */
typedef struct box_bake_threshold_t {
    float light;            /**< Degrees between the directions, 0 for any difference */
    float color;            /**< Largest channel difference of the linear colors over the
                             *   brightest channel of either, 0 for any difference */
} box_bake_threshold_t;

/** The lights of a scene in the last frame they were compared with, directional lights within
 * the thresholds as they were when they last counted as a change */
typedef struct box_bake_light_record_t {
    bool known;             /**< The record holds the lights of a frame */
    bool held;              /**< A directional light of that frame differs from the record
                             *   within the thresholds, which keeps its earlier state */
    box_render_view_lights_t view; /**< Lights of the views in that frame */
    ecs_vec_t lights;       /**< box_render_light_t of that frame */
    ecs_vec_t entities;     /**< ecs_entity_t, the entity of each light */
    ecs_vec_t modes;        /**< uint8_t, the LightBakeMode of each light */
    ecs_vec_t scratch;      /**< box_render_light_t, the lights of a frame being compared */
} box_bake_light_record_t;

/** Receives what a light that differs between two frames reaches.
 *
 * @param ctx Context of the comparison
 * @param light The light as it was or is, NULL when the whole scene changed
 */
typedef void (*box_bake_light_mark_t)(
    void *ctx,
    const box_render_light_t *light);

/** A probe waiting for its capture and its squared distance to the nearest camera */
typedef struct box_bake_pick_t {
    float distance;         /**< Squared distance to the nearest camera of the scene */
    uint32_t probe;         /**< Index of the probe */
} box_bake_pick_t;

/** The lights the probe captures of a scene are lit with in a frame, from the light extract */
typedef struct box_bake_lights_t {
    box_render_view_lights_t first; /**< Lights of a pass over a black ambient: the Mixed and
                                     *   Baked lights, with the ambient of the views */
    box_render_view_lights_t later; /**< Lights of a pass over a previous one, which holds the
                                     *   direct light of the Baked lights: the Mixed lights */
    uint32_t baked;         /**< Light buffer of the Baked lights, 0 for none */
    uint32_t baked_count;   /**< Baked lights */
    uint32_t baked_directional; /**< Directional lights at the start of the Baked lights */
    int32_t count;          /**< Mixed and Baked lights, 0 without LightBake */
    const box_render_light_t *lights; /**< The Mixed and Baked lights, directional first */
    const ecs_entity_t *entities; /**< The entity of each of them */
    const uint8_t *modes;   /**< The LightBakeMode of each of them */
} box_bake_lights_t;

/** Grid of probes of a volume */
typedef struct box_bake_grid_t {
    float origin[3];        /**< World position of the first probe */
    float spacing;          /**< World units between neighbouring probes */
    int32_t size[3];        /**< Probes per axis, 0 for a volume without probes */
} box_bake_grid_t;

/** State of a sector grid besides its volume, see bake_sector.c */
typedef struct box_bake_sector_t box_bake_sector_t;

/** The volume of one scene with LightBake, or of one sector with LightBake that a mover carries */
typedef struct box_bake_volume_t {
    box_probe_scene_t base; /**< The scene of the volume, with LightBake as its entity; a sector
                             *   grid is keyed by its sector, so base.scene is the sector */
    ecs_entity_t sector;    /**< Entity with the Sector of a sector grid, 0 for a scene */
    ecs_entity_t sector_scene; /**< Scene of the sector of a sector grid, 0 for a scene */
    ecs_entity_t mover;     /**< Mover that carries the sector of a sector grid, 0 for none */
    mat4 frame;             /**< Grid frame to world in this frame: the mover without its scale
                             *   for a sector grid, whose grid, probes and lights are in it */
    mat4 rows;              /**< World to grid frame, the inverse of frame */
    box_bake_sector_t *sector_data; /**< State of a sector grid, NULL for a scene */
    int32_t captures;       /**< Probe captures the backend reported for the volume */
    uint32_t handle;        /**< Volume handle, 0 while the grid has no probes */
    int32_t probes;         /**< Probes of the grid */
    box_bake_grid_t grid;   /**< The grid the backend has */
    float probe_spacing;    /**< LightBake.probe_spacing the grid was placed with */
    float bounds_padding;   /**< LightBake.bounds_padding the grid was placed with */
    bool placed;            /**< The grid was placed at least once */
    uint64_t revision;      /**< Static revision of the spatial index of the scene the grid
                             *   was placed at, see box_spatial_static_revision */
    bool converged;         /**< The backend reported every pass of every valid probe */
    bool resort;            /**< The queue is sorted again before the next probes are taken */
    bool debug_warned;      /**< A view with ViewDebug.light_probes was warned that the grid has
                             *   more than BOX_RENDER_DEBUG_PROBES_MAX probes */
    int32_t regrids;        /**< Times the grid was placed again after it had probes */
    bool stream_warned;     /**< The warning that the bake does not support streamed scenes,
                             *   whose static bounds keep changing, was logged */
    float sh[BOX_RENDER_SH_COEFFICIENTS][4]; /**< Irradiance the probes are filled with */
    ecs_entity_t environment; /**< LightBake.environment of this frame */
    uint32_t filled_env;    /**< env_handle the probes were filled with, or rebaked for */
    int32_t filled_content; /**< env_content the probes were filled with, or rebaked for */
    float ambient[BOX_RENDER_SH_COEFFICIENTS][4]; /**< Irradiance of the views of this frame */
    ecs_vec_t valid;        /**< uint32_t, one bit per probe a static surface can use */
    ecs_vec_t checked;      /**< uint32_t, one bit per probe checked again in this frame */
    ecs_vec_t queue;        /**< uint32_t, probes waiting for capture, the nearest last */
    ecs_vec_t flight;       /**< box_bake_flight_t, probes in packets not reported captured */
    ecs_vec_t done;         /**< uint8_t, passes the backend reported for every probe */
    ecs_vec_t sorted;       /**< vec3, cameras the queue was sorted for */
    box_bake_lights_t lights; /**< Lights of the captures in this frame, with the ambient of
                               *   the first view of the scene */
    vec3 min;               /**< Minimum corner of the static bounds of the grid */
    vec3 max;               /**< Maximum corner of the static bounds of the grid */
    int32_t capture_size;   /**< LightBake.capture_size of this frame */
    bool compute;           /**< LightBake.compute of this frame: new captures are scheduled */
    int32_t bounces;        /**< LightBake.bounces of this frame */
    uint32_t generation;    /**< Number of the bake, so captures of an earlier one are ignored */
    int32_t passes;         /**< Passes of the bake, one more than its bounces */
    int32_t submitted;      /**< Passes whose every probe went into a packet */
    int32_t completed;      /**< Passes the backend reported for every valid probe */
    int32_t count;          /**< Probes every pass of the bake captures */
    int32_t valid_count;    /**< Probes a static surface can use */
    int32_t reported[BOX_BAKE_PASSES_MAX]; /**< Probes the backend reported per pass */
    int32_t first;          /**< Probe buffer the first pass writes, later passes alternate */
    int32_t display;        /**< Probe buffer the views sample */
    int32_t stage;          /**< Probe buffer a staged bake writes and shows when done */
    int32_t baked_size;     /**< capture_size the bake started with */
    bool filled;            /**< The buffer the views sample holds the ambient, no pass */
    bool staged;            /**< The bake writes the stage buffer, shown once every pass is in */
    bool copy;              /**< The shown buffer is copied into the stage buffer next packet */
    bool mask;              /**< The shown mask is sent next packet */
    bool fresh;             /**< A bake of every probe started in this frame */
    ecs_vec_t members;      /**< uint32_t, probes the bake captures in every pass */
    ecs_vec_t dirty;        /**< uint32_t, probes a change queued for the next bake */
    ecs_vec_t flags;        /**< uint8_t per probe, 1 while it is in dirty */
    ecs_vec_t shown;        /**< uint32_t, the validity mask views sample with */
    box_bake_light_record_t known; /**< Lights of the captures in the last frame */
    box_bake_threshold_t threshold; /**< Thresholds of the LightBake of this frame */
    int32_t switches;       /**< Times the views switched to a pass of a bake or a bake
                             *   converged, which changes the light reflections capture */
    box_render_place_t place; /**< The sectors the grid of a scene shows in this frame, the place of
                             *   the outdoors; the others do not sample it */
    uint32_t place_key;     /**< Key of that place in the last frame */
    ecs_vec_t place_flags;  /**< bool, its flags, empty when it shows every sector */
} box_bake_volume_t;

/** Main thread state of the bake extract */
typedef struct box_render_bake_t {
    ecs_query_t *bakes;     /**< Entities with LightBake and their scene */
    box_probe_scenes_t volumes; /**< box_bake_volume_t, the volume of each scene */
    ecs_query_t *blends;    /**< Shapes with a TextureBlend, owned or inherited, whose layers
                             *   a change of a layer entity reaches */
    ecs_vec_t hits;         /**< ecs_entity_t, scratch of the overlap queries */
    ecs_vec_t picks;        /**< box_bake_pick_t, scratch of the choice of the next probes */
    ecs_vec_t changes;      /**< box_bake_change_t, shapes changed since the last extract */
    ecs_vec_t layered;      /**< ecs_entity_t, entities whose PbrTextures or TextureTransform
                             *   changed since the last extract, which TextureBlends may use */
    int64_t resolved;       /**< Changes box_bake_changes resolved into regions so far */
    ecs_vec_t regions;      /**< box_bake_region_t, what those shapes covered before and after
                             *   their change, kept until the next extract */
    bool reflecting;        /**< A scene has ReflectionBake, so changes are recorded without a
                             *   LightBake too */
    dvec3 origin;           /**< Render origin of the extract: the grids, bounds and cameras are
                             *   relative to the origin of the world, the captures and the
                             *   volumes are sent relative to it */
    const void *lights_state; /**< State of the light extract, looked up once */
    ecs_map_t light_map;    /**< Light entity to its index in a light record, scratch */
} box_render_bake_t;

/** Singleton that owns the state of the bake extract */
typedef struct RenderBake {
    box_render_bake_t *state; /**< The state */
} RenderBake;

/** Component id of RenderBake */
extern ECS_COMPONENT_DECLARE(RenderBake);

/** Find the volume of a scene, never that of one of its sectors.
 *
 * @param b The state
 * @param scene The scene root
 * @return The volume, NULL when the scene has none
 */
box_bake_volume_t* box_bake_find(
    const box_render_bake_t *b,
    ecs_entity_t scene);

/** Place probes on the lattice (k + 1/2) * spacing over padded bounds, spaced wider above the
 * probes a volume can have.
 *
 * @param min Minimum corner of the bounds
 * @param max Maximum corner of the bounds
 * @param spacing Units between probes, no grid when not positive
 * @param padding Units added on every side of the bounds
 * @param out Receives the grid
 * @return Probes of the grid
 */
int32_t box_bake_place(
    const vec3 min,
    const vec3 max,
    float spacing,
    float padding,
    box_bake_grid_t *out);

/** Take a new grid for a volume when it differs from its grid: resized on its lattice when the
 * backend has probes of the old one, else sent again; validated either way.
 *
 * @param world The world
 * @param b The state
 * @param p The packet
 * @param v The volume
 * @param grid The new grid
 * @param probes Probes of the new grid
 * @param carry Whether the probes the grids share keep their validity, false when the reach of
 *        a probe changed
 */
void box_bake_regrid(
    const ecs_world_t *world,
    box_render_bake_t *b,
    box_render_packet_t *p,
    box_bake_volume_t *v,
    const box_bake_grid_t *grid,
    int32_t probes,
    bool carry);

/** Write the SH irradiance of the hemisphere ambient of view lights.
 *
 * @param l The lights
 * @param out Receives the coefficients
 */
void box_bake_ambient(
    const box_render_view_lights_t *l,
    float out[BOX_RENDER_SH_COEFFICIENTS][4]);

/** Get the transform of an entity relative to the mover that carries it, composed from the
 * local transforms in between, so it does not change while only the mover moves.
 *
 * @param world The world
 * @param e The entity
 * @param mover The mover, an ancestor of the entity or the entity itself
 * @param out Receives the transform, times the scale of the mover
 * @return Whether the mover is the entity or one of its ancestors
 */
bool box_bake_relative(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t mover,
    mat4 out);

/** Find the sector grid of a sector.
 *
 * @param b The state
 * @param sector Entity with the Sector
 * @return The volume, NULL when the sector has none
 */
box_bake_volume_t* box_bake_find_sector(
    const box_render_bake_t *b,
    ecs_entity_t sector);

/** Keep the sector grid of a LightBake on a Sector for this frame: its settings, the mover, the
 * frame of the grid, its placement in that frame and its portals.
 *
 * @param world The world
 * @param b The state
 * @param p The packet
 * @param scene Scene of the sector
 * @param sector Entity with the Sector and the LightBake
 * @param bake The LightBake
 */
void box_bake_sector_update(
    ecs_world_t *world,
    box_render_bake_t *b,
    box_render_packet_t *p,
    ecs_entity_t scene,
    ecs_entity_t sector,
    const LightBake *bake);

/** Mark the probes of a sector grid inside its sector as valid.
 *
 * @param v The volume, with its grid placed
 */
void box_bake_sector_validate(
    box_bake_volume_t *v);

/** Point the views of the packet at the sector grid of their scene nearest their camera, give the
 * sector grids of the scenes of the views their lights and collect those cameras in grid frames.
 *
 * @param world The world
 * @param b The state
 * @param p The packet
 */
void box_bake_sector_views(
    ecs_world_t *world,
    box_render_bake_t *b,
    box_render_packet_t *p);

/** Write the frame, sector and portals of a sector grid into a volume description.
 *
 * @param v The volume
 * @param desc The description
 */
void box_bake_sector_desc(
    box_bake_volume_t *v,
    box_render_volume_desc_t *desc);

/** Send the frame of every sector grid the backend has whose frame changed since it was sent.
 *
 * @param b The state
 * @param p The packet
 */
void box_bake_sector_frames(
    box_render_bake_t *b,
    box_render_packet_t *p);

/** Queue the probes of a sector grid a change of the lights its mover carries can reach,
 * compared in the grid frame, so a mover that moves and turns changes none.
 *
 * @param v The volume
 */
void box_bake_sector_lights(
    box_bake_volume_t *v);

/** Destroy the light buffers of a sector grid, when its sector lost its LightBake.
 *
 * @param v The volume, nothing happens for a scene
 * @param p The packet, receives the destroys
 */
void box_bake_sector_release(
    box_bake_volume_t *v,
    box_render_packet_t *p);

/** Free the state of a sector grid; its light buffers go with the backend or were released.
 *
 * @param v The volume, nothing happens for a scene
 */
void box_bake_sector_fini(
    box_bake_volume_t *v);

/** Get the index of the sector of a sector grid in the portal index, whose carried batches its
 * captures draw (box_sector_owner_admits).
 *
 * @param v The volume
 * @return Index of the sector, -1 for a scene or a sector the index does not hold
 */
int32_t box_bake_sector_index(
    const box_bake_volume_t *v);

/** Check whether a probe of a volume is one a static surface can use.
 *
 * @param v The volume
 * @param probe Index of the probe
 * @return Whether the probe is valid
 */
bool box_bake_valid(
    const box_bake_volume_t *v,
    uint32_t probe);

/** Get the world position of a probe of a volume.
 *
 * @param v The volume
 * @param index Index of the probe
 * @param out Receives the position
 */
void box_bake_probe_position(
    const box_bake_volume_t *v,
    uint32_t index,
    vec3 out);

/** Get how far on any axis a point of a static surface can be from a probe it blends: a spacing
 * inside the grid, where it blends the corners of its cell, and as far past it as negative
 * padding moves the border probes off the bounds, where it clamps to them.
 *
 * @param v The volume
 * @return The distance in world units
 */
float box_bake_reach(
    const box_bake_volume_t *v);

/** Check whether a static surface can use a probe: it is outside static geometry and a static
 * shape lies within the reach of it on every axis.
 *
 * @param world The world
 * @param b The state, owns the scratch of the overlap queries
 * @param cache The mesh cache
 * @param v The volume
 * @param pos The position of the probe
 * @return Whether the probe is usable
 */
bool box_bake_usable(
    const ecs_world_t *world,
    box_render_bake_t *b,
    const box_mesh_cache_t *cache,
    const box_bake_volume_t *v,
    const vec3 pos);

/** Queue a probe of a volume for the next bake when it is valid and not queued yet.
 *
 * @param v The volume
 * @param probe Index of the probe
 */
void box_bake_mark(
    box_bake_volume_t *v,
    uint32_t probe);

/** Queue every valid probe of a volume for the next bake.
 *
 * @param v The volume
 */
void box_bake_mark_all(
    box_bake_volume_t *v);

/** Get the state of the bake extract of a world.
 *
 * @param world The world
 * @return The state, NULL without the extract
 */
box_render_bake_t* box_bake_state(
    const ecs_world_t *world);

/** Collect the regions the shapes that changed since the last extract covered before and after
 * their change into the regions of the state, and queue the probes they can reach.
 *
 * @param world The world
 * @param b The state
 */
void box_bake_changes(
    ecs_world_t *world,
    box_render_bake_t *b);

/** Queue the probes a change of the lights of the scene of a volume can reach since the last
 * frame, light by light (a change of bake mode included): a point or spot light the probes
 * within its range, a directional light or the default sun the whole scene.
 *
 * A directional light counts only past the thresholds of the volume.
 *
 * Reads the lights box_bake_scene_lights gave the volume in this frame.
 *
 * @param b The state
 * @param v The volume
 */
void box_bake_lights(
    box_render_bake_t *b,
    box_bake_volume_t *v);

/** Prepare an empty light record.
 *
 * @param r The record
 */
void box_bake_light_record_init(
    box_bake_light_record_t *r);

/** Free a light record.
 *
 * @param r The record
 */
void box_bake_light_record_fini(
    box_bake_light_record_t *r);

/** Compare the lights of a frame with a record and keep them in it.
 *
 * Once the record knows a frame, mark receives NULL when the default sun came or went, or with
 * ambient when the ambient light changed.
 *
 * Otherwise it receives each light added, removed or changed, its bake mode included, matched
 * by entity, as it was and as it is. A directional light within the thresholds is no change:
 * the record keeps its state, so small changes add up, and held of the record is set.
 *
 * @param map Scratch map of light entities
 * @param r The record
 * @param view The lights of the views in this frame
 * @param frame The lights in this frame
 * @param ambient Whether a change of the ambient light changes the whole scene
 * @param threshold How far a directional light may drift without counting
 * @param mark Receives what changed
 * @param ctx Context of mark
 */
void box_bake_lights_compare(
    ecs_map_t *map,
    box_bake_light_record_t *r,
    const box_render_view_lights_t *view,
    const box_bake_light_set_t *frame,
    bool ambient,
    const box_bake_threshold_t *threshold,
    box_bake_light_mark_t mark,
    void *ctx);

/** Get the lights the views of a scene and its reflection captures are lit with in this frame:
 * every light, the Baked ones excepted when the scene has LightBake. Empty for a scene without
 * light entities, which the default sun lights.
 *
 * @param state The state of the light extract
 * @param scene The scene, 0 for the default scene
 * @param out Receives the lights, valid until the next light extract
 */
void box_bake_view_lights(
    const void *state,
    ecs_entity_t scene,
    box_bake_light_set_t *out);

/** Get the lights the probe captures of a scene are lit with in this frame.
 *
 * A pass over a black ambient is lit by the Mixed and Baked lights, a later pass by the Mixed
 * ones, whose first directional light shadows it; the projection adds the direct light of the
 * Baked lights to every probe.
 *
 * While every light is Mixed both are the lights of the views. A scene without light entities
 * is lit by the default sun the views have.
 *
 * @param state The state of the light extract
 * @param scene The scene, 0 for the default scene
 * @param view The lights of the views of the scene, with their ambient
 * @param out Receives the lights, valid until the next light extract
 */
void box_bake_scene_lights(
    const void *state,
    ecs_entity_t scene,
    const box_render_view_lights_t *view,
    box_bake_lights_t *out);

/** Take the lights of the sectors a place does not show from the lights of the captures of a
 * scene (box_bake_scene_lights).
 *
 * @param state The state of the light extract
 * @param p The packet, receives their light buffers
 * @param scene The scene, 0 for the default scene
 * @param place The place, whose key is 0 when it shows every sector: the lights stay as they are
 * @param out The lights, updated
 */
void box_bake_place_lights(
    const void *state,
    box_render_packet_t *p,
    ecs_entity_t scene,
    const box_render_place_t *place,
    box_bake_lights_t *out);

/** Take the lights of the sectors a place does not show from the lights of the views of a scene,
 * for a reflection capture. In an apart sector its own directional lights, if any, light the
 * captures, else those of the scene unless its SectorLight.sun is 0.
 *
 * @param world The world
 * @param state The state of the light extract
 * @param p The packet, receives their light buffer
 * @param scene The scene, 0 for the default scene
 * @param sector Entity of the sector the probe is in, 0 for the outdoors
 * @param place The place, whose key is 0 when it shows every sector: the lights stay as they are
 * @param out The lights, updated, their ambient left as it is
 */
void box_bake_place_view_lights(
    const ecs_world_t *world,
    const void *state,
    box_render_packet_t *p,
    ecs_entity_t scene,
    ecs_entity_t sector,
    const box_render_place_t *place,
    box_render_view_lights_t *out);

/** Register the observers of the changes of static shapes that rebake the probes near them.
 *
 * @param world The world
 * @param b The state
 */
void box_bake_observers(
    ecs_world_t *world,
    box_render_bake_t *b);

/** Register the system that keeps the irradiance probe volume of every scene with LightBake.
 *
 * Runs after the light extract, because the probes start out as the ambient light of the views
 * of their scene. Views with lighting.baked sample the volume of their scene.
 *
 * A volume is a grid over the static bounds of its scene plus bounds_padding, probe_spacing
 * apart; it is sent again when the grid changes and refilled when the ambient changes.
 *
 * @param world The world
 */
void box_render_bake_init(
    ecs_world_t *world);

/** Find the probe of the volume of a scene nearest to a position.
 *
 * @param world The world
 * @param scene The scene, 0 for the default scene
 * @param position The position
 * @param out Receives the probe
 * @return false when the scene has no probes
 */
bool box_render_bake_probe(
    const ecs_world_t *world,
    ecs_entity_t scene,
    const vec3 position,
    box_render_probe_t *out);

#endif
