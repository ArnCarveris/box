/**
 * @file pcg/model.h
 * @brief Internal state and operations shared by the procedural model passes.
 */

#ifndef BOX_PCG_MODEL_H
#define BOX_PCG_MODEL_H

#include "place_area.h"
#include "../geometry/paths.h"
#include "../spatial/bvh.h"

enum {
    PcgRenewClaim = 1,
    PcgRenewAttachment = 2,
    PcgRenewGround = 4,
    PcgRenewLink = 8
};

/** Path samples used to interpolate cross sections by distance */
typedef struct pcg_sections_t {
    const box_path_arc_t *arc;  /**< Arc length table */
    const PathPoint *points;    /**< Per point overrides */
    int count;                  /**< Number of point overrides */
    float width, height;        /**< Default dimensions */
} pcg_sections_t;

/** Position and heading of a procedural element */
typedef struct pcg_pose_t {
    float x, y, z, yaw;         /**< Coordinates and rotation around the vertical axis */
} pcg_pose_t;

/** Planar segment of a path or footprint */
typedef struct pcg_line_t {
    float x, z, dx, dz, length, station; /**< Start, direction, length and initial station */
    int side;                   /**< Side index of the footprint */
    float arc_length, width, width_delta; /**< Arc length, initial width and width change */
} pcg_line_t;

/** Resolved geometry for proximity and intersection queries */
typedef struct pcg_shape_t {
    ecs_entity_t e, type;       /**< Entity and component that define the shape */
    pcg_pose_t pose;            /**< Transform of the shape */
    ecs_vec_t lines;            /**< Segments of the outline or path */
    float width, height, minx, minz, maxx, maxz; /**< Dimensions and horizontal bounds */
    float overhang, radius;     /**< Roof extension and bounding radius */
    bool closed, path, loop, geometry; /**< Enclosure, path, loop and mesh flags */
    uint64_t geometry_hash, revision; /**< Hash of the geometry and cache revision */
    const TerrainWater *water;  /**< Water settings when the shape represents water */
} pcg_shape_t;

/** Space reserved by an accepted claim */
typedef struct PcgOccupied {
    pcg_pose_t pose;            /**< Center and orientation */
    float width, height, depth; /**< Full dimensions of the reserved box */
} PcgOccupied;

/** A surface observation used to invalidate generated output */
typedef struct pcg_ground_sample_t {
    ecs_entity_t terrain, owner, other; /**< Terrain and entities that depend on the sample */
    float x, z, height;         /**< Horizontal location and measured height */
    bool found;                 /**< Whether the surface was found */
    int producer;               /**< Producer that requested the sample */
    float y;                    /**< Vertical coordinate of the query */
    bool water;                 /**< Whether to sample water */
} pcg_ground_sample_t;

/** Destination and ownership of ground samples collected during evaluation */
typedef struct PcgGroundSamples {
    ecs_vec_t *collect;         /**< Vector receiving samples */
    ecs_entity_t owner, other;  /**< Entities involved in the rule */
    int producer;               /**< Producer to invalidate on changes */
} PcgGroundSamples;

/** Provenance of an entity created by a generation rule */
typedef struct PcgOutput {
    ecs_entity_t type, owner, producer, other; /**< Output type, owner, rule and related entity */
    int64_t frame;              /**< Last evaluation that retained the output */
} PcgOutput;

/** Association of a generated entity with its owner and producer */
typedef struct pcg_output_owner_t {
    ecs_entity_t e, owner, producer; /**< Output entity, owner and producer */
} pcg_output_owner_t;

typedef struct pcg_claim_state_t pcg_claim_state_t;

/** Claim being evaluated in the current generation pass */
typedef struct pcg_claim_t {
    ecs_entity_t e, source;     /**< Claimant and source */
    pcg_pose_t pose;            /**< Preferred position and orientation */
    PcgClaim c;                 /**< Requested space and constraints */
    PcgClaimed result;          /**< Outcome of conflict resolution */
    float slide;                /**< Displacement from the initial pose */
    int tier;                   /**< Priority tier */
    pcg_claim_state_t *state;   /**< Persistent decision for this claim */
    bool dirty, publish, seen;  /**< Recheck, publish and visitation flags */
} pcg_claim_t;

/** Previous adjustment of a vertically supported object */
typedef struct PcgPlumbState {
    double y, applied;          /**< Original and applied vertical positions */
    float height, extent;       /**< Reference height and vertical extent */
} PcgPlumbState;

/** Transformed socket considered for a link */
typedef struct pcg_port_t {
    ecs_entity_t e;             /**< Socket entity */
    ecs_entity_t host;          /**< Entity supporting the socket */
    pcg_pose_t pose;            /**< Location and facing */
    uint32_t order;             /**< Stable order for breaking ties */
    bool used, dirty, check;    /**< Connection, movement and clearance flags */
} pcg_port_t;

/** Cached link candidate and its clearance result */
typedef struct pcg_connection_t {
    ecs_entity_t root, rule, a, b, output; /**< Root, rule, endpoints and generated entity */
    float length;               /**< Horizontal length */
    bool tested, clear;         /**< Whether clearance was tested and passed */
} pcg_connection_t;

/** Identity of the geometry generated for a water surface */
typedef struct PcgWaterMesh {
    uint64_t hash;              /**< Hash of mesh inputs */
} PcgWaterMesh;

/** Dependencies and cached results of incremental model evaluation */
typedef struct pcg_changes_t {
    ecs_map_t watched, parents, pending, active; /**< Observed inputs, ancestors and queued and
                                 *   current changes */
    ecs_map_t port_indices, next_port_indices, socket_orders, next_socket_orders; /**< Port
                                 *   indices and socket orders for both passes */
    ecs_map_t kinds, claims, renewed, blocked, visibility, geometry; /**< Targets, claim state,
                                 *   renewals, obstacles, visibility and shape hashes */
    ecs_vec_t impacts;          /**< Regions affected by input changes */
    ecs_vec_t links, next_links, ports, next_ports; /**< Connections and endpoints for both
                                 *   passes */
    ecs_map_t kept_links, socket_areas; /**< Retained connections and socket regions */
    box_bvh_t occupied;         /**< Spatial index of occupied claims */
    ecs_vec_t claim_indices, ordered_claims, output_owners; /**< Spatial indices, claims in
                                 *   priority order and output owners */
    int free_claim;             /**< First reusable claim slot */
    bool rebuild, templates, targets, roofs, water, full; /**< Invalidation flags for the model
                                 *   passes */
    uint64_t ground_revision, water_revision; /**< Terrain and water versions last sampled */
    ecs_vec_t ground_samples;   /**< Surface observations retained across passes */
} pcg_changes_t;

/** Horizontal bounds affected by a change to a shape */
typedef struct pcg_extent_t {
    ecs_entity_t e, type;       /**< Entity and type of the shape */
    float minx, minz, maxx, maxz; /**< Minimum and maximum horizontal coordinates */
} pcg_extent_t;

extern ECS_COMPONENT_DECLARE(PcgOccupied);
extern ECS_COMPONENT_DECLARE(PcgGroundSamples);
extern ECS_COMPONENT_DECLARE(PcgOutput);
extern ECS_COMPONENT_DECLARE(PcgPlumbState);
extern ECS_TAG_DECLARE(PcgHidden);
extern ECS_COMPONENT_DECLARE(PcgWaterMesh);

/** Measure the width and depth of a footprint.
 *
 * @param fp Points of the footprint
 * @param width Receives the width
 * @param depth Receives the depth
 */
void pcg_dimensions(
    const ecs_vec_t *fp,
    float *width,
    float *depth);

/** Find an interface implementation on an entity.
 *
 * @param w The world
 * @param e Entity to inspect
 * @param base Base component type
 * @return Component derived from the base or zero
 */
ecs_entity_t pcg_component(
    const ecs_world_t *w,
    ecs_entity_t e,
    ecs_entity_t base);

/** Look up a reflected member by name.
 *
 * @param w The world
 * @param type Component type
 * @param name Member name
 * @return Member or NULL
 */
const ecs_member_t *pcg_member(
    const ecs_world_t *w,
    ecs_entity_t type,
    const char *name);

/** Read a floating point template parameter.
 *
 * @param w The world
 * @param e Entity to inspect
 * @param t Component to read
 * @param name Member name
 * @return Member value or zero
 */
float pcg_float(
    const ecs_world_t *w,
    ecs_entity_t e,
    ecs_entity_t t,
    const char *name);

/** Copy matching interface fields into a template value.
 *
 * @param w The world
 * @param dst Destination storage
 * @param type Component type
 * @param ptr Address of the source value
 * @return Whether a field changed
 */
bool pcg_fill(
    const ecs_world_t *w,
    ecs_value_t dst,
    ecs_entity_t type,
    const void *ptr);

/** Check whether a cubic segment encodes a straight line.
 *
 * @param c Cubic control points
 * @return True for equally spaced controls
 */
bool pcg_linear_segment(
    const vec3 *c);

/** Collect arc and cross section data for repeated sampling.
 *
 * @param w The world
 * @param e Entity to inspect
 * @param arc Arc length table
 * @param type Component type
 * @return Path section data
 */
pcg_sections_t pcg_sections(
    const ecs_world_t *w,
    ecs_entity_t e,
    const box_path_arc_t *arc,
    ecs_entity_t type);

/** Evaluate the path and interpolate its width and height.
 *
 * @param sections Path sections to sample
 * @param station Distance along the path
 * @return Section at the station
 */
PcgSection pcg_section_at(
    const pcg_sections_t *sections,
    float station);

/** Compose a parent pose with a local pose.
 *
 * @param p Frame of reference
 * @param q Local pose
 * @return Transformed pose
 */
pcg_pose_t pcg_transform(
    pcg_pose_t p,
    pcg_pose_t q);

/** Express a world pose in a parent frame.
 *
 * @param p Frame of reference
 * @param q World pose
 * @return Local pose
 */
pcg_pose_t pcg_local(
    pcg_pose_t p,
    pcg_pose_t q);

/** Apply an entity hierarchy to a local pose.
 *
 * @param w The world
 * @param e Entity to inspect
 * @param p Local pose to transform
 * @return World pose
 */
pcg_pose_t pcg_world_pose(
    const ecs_world_t *w,
    ecs_entity_t e,
    pcg_pose_t p);

/** Resolve the position and yaw of an entity.
 *
 * @param w The world
 * @param e Entity to inspect
 * @return World pose
 */
pcg_pose_t pcg_pose(
    const ecs_world_t *w,
    ecs_entity_t e);

/** Check whether an entity belongs to a hierarchy.
 *
 * @param w The world
 * @param e Entity to inspect
 * @param root Root of the hierarchy
 * @return True below the root
 */
bool pcg_under(
    const ecs_world_t *w,
    ecs_entity_t e,
    ecs_entity_t root);

/** Sample terrain at a horizontal location.
 *
 * @param w The world
 * @param terrain Terrain entity
 * @param x Horizontal X coordinate
 * @param z Horizontal Z coordinate
 * @param height Receives the ground elevation
 * @return Whether a height was available
 */
bool pcg_height(
    const ecs_world_t *w,
    ecs_entity_t terrain,
    float x,
    float z,
    float *height);

/** Find the ground associated with a model entity.
 *
 * @param w The world
 * @param e Entity to inspect
 * @return Terrain entity or zero
 */
ecs_entity_t pcg_ground_of(
    const ecs_world_t *w,
    ecs_entity_t e);

/** Evaluate the supporting surface at a pose.
 *
 * @param w The world
 * @param terrain Terrain entity
 * @param p Position and heading
 * @return Surface height
 */
float pcg_surface_at(
    const ecs_world_t *w,
    ecs_entity_t terrain,
    pcg_pose_t p);

/** Sample the surface beneath an entity.
 *
 * @param w The world
 * @param e Entity to inspect
 * @param p Position and heading
 * @return Surface height
 */
float pcg_surface(
    const ecs_world_t *w,
    ecs_entity_t e,
    pcg_pose_t p);

/** Accumulate bounds for the meshes of a hierarchy.
 *
 * @param w The world
 * @param e Entity to inspect
 * @param bounds Receives the mesh bounds
 * @return Hash of the contributing geometry
 */
uint64_t pcg_mesh_bounds(
    const ecs_world_t *w,
    ecs_entity_t e,
    WorldBounds *bounds);

/** Build the spatial description of a model instance.
 *
 * @param w The world
 * @param e Entity to inspect
 * @param t Component to read
 * @return Shape with owned line segments
 */
pcg_shape_t pcg_shape(
    const ecs_world_t *w,
    ecs_entity_t e,
    ecs_entity_t t);

/** Project a point onto a horizontal segment.
 *
 * @param l Segment to project onto
 * @param x Horizontal X coordinate
 * @param z Horizontal Z coordinate
 * @return Clamped segment parameter
 */
float pcg_project(
    const pcg_line_t *l,
    float x,
    float z);

/** Evaluate the width of a water strip.
 *
 * @param t Water settings
 * @param base Default path width
 * @param sample Width sampled along the path
 * @return Width at the sample
 */
float pcg_water_width(
    const TerrainWater *t,
    float base,
    float sample);

/** Find the nearest point of a shape.
 *
 * @param w The world
 * @param s Shape to query
 * @param x Horizontal X coordinate
 * @param z Horizontal Z coordinate
 * @return Distance, position and local frame
 */
PcgNear pcg_near_shape(
    const ecs_world_t *w,
    const pcg_shape_t *s,
    float x,
    float z);

/** Intersect two horizontal line segments.
 *
 * @param a First segment
 * @param b Second segment
 * @param t Receives the parameter on the first segment
 * @param u Receives the parameter on the second segment
 * @return Whether the intersection lies on both segments
 */
bool pcg_intersect(
    pcg_line_t a,
    pcg_line_t b,
    float *t,
    float *u);

/** Collect active entities matching an id.
 *
 * @param w The world
 * @param id Component or pair to observe
 * @return Owned vector of entities
 */
ecs_vec_t pcg_entities(
    const ecs_world_t *w,
    ecs_entity_t id);

/** Collect instances of a procedural type.
 *
 * @param w The world
 * @param type Component type
 * @return Owned vector of instances
 */
ecs_vec_t pcg_instances(
    const ecs_world_t *w,
    ecs_entity_t type);

/** Watch a spatial input for changes.
 *
 * @param w The world
 * @param watch Dependencies to observe
 * @param e Entity to inspect
 */
void pcg_watch_input(
    const ecs_world_t *w,
    box_terrain_watch_t *watch,
    ecs_entity_t e);

/** Find the nearest shape matching a type within a radius.
 *
 * @param w The world
 * @param type Component type
 * @param skip Entity to exclude
 * @param x Horizontal X coordinate
 * @param z Horizontal Z coordinate
 * @param radius Search radius
 * @return Nearest match or an empty result
 */
PcgNear pcg_nearest(
    const ecs_world_t *w,
    ecs_entity_t type,
    ecs_entity_t skip,
    float x,
    float z,
    float radius);

/** Cache an area mask for the duration of an evaluation.
 *
 * @param ev Current evaluation
 * @param e Entity to inspect
 * @return Compiled clipping shape
 */
const box_pcg_shape_t *pcg_clip_shape(
    box_pcg_eval_t *ev,
    ecs_entity_t e);

/** Derive a seed from the enclosing template and hierarchy.
 *
 * @param w The world
 * @param e Entity to inspect
 * @return Stable seed
 */
int32_t pcg_seed(
    const ecs_world_t *w,
    ecs_entity_t e);

/** Set the local position and yaw of a generated entity.
 *
 * @param w The world
 * @param e Entity to inspect
 * @param pose Position and heading
 */
void pcg_position(
    ecs_world_t *w,
    ecs_entity_t e,
    pcg_pose_t pose);

/** Find or create an output owned by a producer.
 *
 * @param w The world
 * @param parent Parent entity
 * @param key Stable output identifier
 * @param type Component type
 * @param producer Rule that generated the output
 * @param other Related entity
 * @return Output entity or zero
 */
ecs_entity_t pcg_output(
    ecs_world_t *w,
    ecs_entity_t parent,
    uint64_t key,
    ecs_entity_t type,
    ecs_entity_t producer,
    ecs_entity_t other);

/** Instantiate an emission at a local pose.
 *
 * @param w The world
 * @param parent Parent entity
 * @param key Stable output identifier
 * @param value Component value
 * @param pose Position and heading
 * @param base Interface type of the supplied arguments
 * @param args Arguments supplied to the template
 * @return Output entity or zero
 */
ecs_entity_t pcg_emit_at(
    ecs_world_t *w,
    ecs_entity_t parent,
    uint64_t key,
    ecs_value_t value,
    pcg_pose_t pose,
    ecs_entity_t base,
    const void *args);

/** Run the placement passes affected by model changes.
 *
 * @param w The world
 * @param changes Model dependencies and changes
 */
void pcg_resolve(
    ecs_world_t *w,
    pcg_changes_t *changes);

/** Check clearance state along a hierarchy.
 *
 * @param w The world
 * @param s Model dependencies and changes
 * @param e Entity to inspect
 * @return True when an ancestor or the entity is blocked
 */
bool pcg_blocked(
    const ecs_world_t *w,
    const pcg_changes_t *s,
    ecs_entity_t e);

/** Refresh visibility for entities subject to clearance rules.
 *
 * @param w The world
 * @param changes Model dependencies and changes
 */
void pcg_clear(
    ecs_world_t *w,
    pcg_changes_t *changes);

/** Measure the height added by a roof at a point.
 *
 * @param w The world
 * @param e Entity to inspect
 * @param x Horizontal X coordinate
 * @param z Horizontal Z coordinate
 * @return Roof height above the support
 */
float pcg_roof_surface(
    const ecs_world_t *w,
    ecs_entity_t e,
    float x,
    float z);

/** Fit supports to the surfaces beneath them.
 *
 * @param w The world
 * @param changes Model dependencies and changes
 */
void pcg_plumb(
    ecs_world_t *w,
    pcg_changes_t *changes);

/** Append cached bounds for instances of a target type.
 *
 * @param w The world
 * @param changes Model dependencies and changes
 * @param out Receives the matching shapes
 * @param type Component type
 */
void pcg_bounds(
    ecs_world_t *w,
    pcg_changes_t *changes,
    ecs_vec_t *out,
    ecs_entity_t type);

/** Resolve claims and update the occupied volumes.
 *
 * @param w The world
 * @param changes Model dependencies and changes
 */
void pcg_claims(
    ecs_world_t *w,
    pcg_changes_t *changes);

/** Release the retained socket orders of all rules.
 *
 * @param orders Socket traversal orders to release
 */
void pcg_socket_orders_clear(
    ecs_map_t *orders);

/** Apply link and placement rules to sockets of an area.
 *
 * @param w The world
 * @param root Root of the hierarchy
 * @param rules Rules to evaluate
 * @param changes Model dependencies and changes
 */
void pcg_sockets(
    ecs_world_t *w,
    ecs_entity_t root,
    const ecs_vec_t *rules,
    pcg_changes_t *changes);

/** Check whether placement requires individual entities.
 *
 * @param w The world
 * @param a Placement area
 * @return Whether the area needs entity evaluation
 */
bool pcg_entity_rules(
    const ecs_world_t *w,
    const box_pcg_area_t *a);

/** Find the terrain used to stream a water mesh.
 *
 * @param w The world
 * @param e Entity to inspect
 * @return Terrain entity or zero
 */
ecs_entity_t pcg_water_ground(
    const ecs_world_t *w,
    ecs_entity_t e);

/** Update the meshes of changed bodies of water.
 *
 * @param w The world
 */
void pcg_water_update(
    ecs_world_t *w);

/** Check for pending model changes on an entity.
 *
 * @param s Model dependencies and changes
 * @param e Entity to inspect
 * @return Whether the entity needs an update
 */
bool pcg_dirty(
    const pcg_changes_t *s,
    ecs_entity_t e);

/** Check which producers were renewed for an entity.
 *
 * @param s Model dependencies and changes
 * @param e Entity to inspect
 * @param flags Output classes being renewed
 * @return Whether any requested producer ran
 */
bool pcg_renewed(
    const pcg_changes_t *s,
    ecs_entity_t e,
    int flags);

/** Track the ancestors that can move a model input.
 *
 * @param w The world
 * @param s Model dependencies and changes
 * @param e Entity to inspect
 */
void pcg_track_parents(
    const ecs_world_t *w,
    pcg_changes_t *s,
    ecs_entity_t e);

/** Test a horizontal extent against a neighborhood.
 *
 * @param box Affected bounds
 * @param p Position and heading
 * @param radius Search radius
 * @return True if the bounds overlap
 */
bool pcg_overlaps(
    const pcg_extent_t *box,
    pcg_pose_t p,
    float radius);

/** Get or compute the spatial description of a target.
 *
 * @param w The world
 * @param s Model dependencies and changes
 * @param e Entity to inspect
 * @param type Component type
 * @return Cached target shape
 */
const pcg_shape_t *pcg_target_shape(
    const ecs_world_t *w,
    pcg_changes_t *s,
    ecs_entity_t e,
    ecs_entity_t type);

/** Discard cached shapes affected by changes to the model.
 *
 * @param w The world
 * @param s Model dependencies and changes
 */
void pcg_invalidate_shapes(
    ecs_world_t *w,
    pcg_changes_t *s);

/** Compute the regions influenced by changed inputs.
 *
 * @param w The world
 * @param s Model dependencies and changes
 */
void pcg_influence(
    ecs_world_t *w,
    pcg_changes_t *s);

/** Test an area for changes to relevant shape types.
 *
 * @param s Model dependencies and changes
 * @param p Position and heading
 * @param radius Search radius
 * @param types Component types to consider
 * @param count Number of component types
 * @return Whether the neighborhood changed
 */
bool pcg_affected(
    const pcg_changes_t *s,
    pcg_pose_t p,
    float radius,
    const ecs_entity_t *types,
    int count);

/** Include a changed occupied volume in the affected regions.
 *
 * @param s Model dependencies and changes
 * @param space Space reserved by the claim
 */
void pcg_occupancy_impact(
    pcg_changes_t *s,
    const PcgOccupied *space);

/** Start observing newly referenced target types.
 *
 * @param w The world
 * @param s Model dependencies and changes
 */
void pcg_watch_targets(
    ecs_world_t *w,
    pcg_changes_t *s);

/** Watch the template types used by procedural rules.
 *
 * @param w The world
 * @param s Model dependencies and changes
 */
void pcg_watch_templates(
    ecs_world_t *w,
    pcg_changes_t *s);

/** Release the model change tracker and its caches.
 *
 * @param ctx Callback context
 */
void pcg_changes_free(
    void *ctx);

/** Initialize the change tracker and register input observers.
 *
 * @param w The world
 * @return Model change tracker
 */
pcg_changes_t *pcg_changes_init(
    ecs_world_t *w);

/** Include spatial conditions and their inputs in the area hash.
 *
 * @param w The world
 * @param a Placement area
 * @param cfg Area settings
 * @param watch Dependencies to observe
 * @param h Running hash
 * @return Updated hash
 */
uint64_t pcg_conditions_hash(
    const ecs_world_t *w,
    box_pcg_area_t *a,
    const PcgArea *cfg,
    box_terrain_watch_t *watch,
    uint64_t h);

/** Remove placements covered by an exclusion mask.
 *
 * @param world The world
 * @param mask Exclusion entity
 * @param placements Generated placements
 */
void box_pcg_exclude(
    const ecs_world_t *world,
    ecs_entity_t mask,
    ecs_vec_t *placements);

/** Resolve a weighted placement rule for a seed.
 *
 * @param w The world
 * @param value Component value
 * @param seed Random seed
 * @param placement Placement settings
 * @return Selected emission value
 */
ecs_value_t pcg_choice(
    const ecs_world_t *w,
    ecs_value_t value,
    int seed,
    PcgPlacement *placement);

/** Update a generated path and its point attributes when they differ.
 *
 * @param w The world
 * @param e Entity to inspect
 * @param path Path geometry
 * @param points Attributes at the path points
 */
void pcg_path_set(
    ecs_world_t *w,
    ecs_entity_t e,
    const Path3D *path,
    const PathPoints *points);

#endif
