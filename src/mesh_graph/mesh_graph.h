/**
 * @file mesh_graph/mesh_graph.h
 * @brief Private state of box.mesh: node kinds, graphs, the value cache and evaluation plans.
 *
 * The build on the main thread walks a graph into a plan: a snapshot of every node in
 * topological order with its content hash. A worker evaluates the plan, the completion on the
 * main thread caches its values and gives the shapes their meshes.
 */

#ifndef BOX_MESH_GRAPH_INTERNAL_H
#define BOX_MESH_GRAPH_INTERNAL_H

#include <box.h>
#include "../jobs/jobs.h"

/* Values are the same on every platform: no fused multiply-adds the compiler picks */
#ifdef __clang__
#pragma STDC FP_CONTRACT OFF
#endif

/** Bytes the value cache holds when MeshGraphCache sets no budget */
#define BOX_MESH_CACHE_BUDGET (256ll * 1024 * 1024)

/** The golden angle in radians, the turn between the children of a spiral by default */
#define BOX_MG_GOLDEN_ANGLE (2.39996323f)

/** Most nodes a graph reaches */
#define BOX_MESH_GRAPH_NODES (4096)

/** Seconds a headless frame waits at most for the evaluations in flight */
#define BOX_MESH_HEADLESS_WAIT (30.0)

/** An input port of a registered node kind */
typedef struct box_mg_port_t {
    const char *name;            /**< Name of the member, owned */
    ecs_size_t offset;           /**< Offset of the member */
    MeshValueType type;          /**< Type the input node must output */
    bool list;                   /**< The member is an ecs_vec(ecs_entity_t) of input nodes */
    bool optional;               /**< The input may have no node */
} box_mg_port_t;

/** A parameter of a registered node kind: a member copied into the snapshot of a node */
typedef struct box_mg_param_t {
    ecs_size_t offset;           /**< Offset of the member */
    ecs_size_t size;             /**< Bytes of the member */
} box_mg_param_t;

/** A registered node kind */
typedef struct box_mg_kind_t {
    int32_t id;                  /**< Id of the kind, from 1 */
    ecs_entity_t component;      /**< Component of the nodes */
    ecs_size_t size;             /**< Size of the component */
    MeshValueType output;        /**< Type of the value */
    int32_t input_count;         /**< Inputs in inputs */
    box_mg_port_t inputs[BOX_MESH_NODE_INPUTS]; /**< Inputs */
    int32_t param_count;         /**< Parameters in params */
    box_mg_param_t *params;      /**< The members of the component that are not inputs, owned */
    box_mesh_node_capture_t capture; /**< Reads a source node on the main thread */
    box_mesh_node_eval_t eval;   /**< Computes the value on a worker */
    box_mesh_node_lod_t lod;     /**< Reduces a snapshot for a level of detail, NULL for none */
    box_mesh_lod_rule_t lod_rule; /**< Reduces a member of a snapshot for a level of detail */
    uint32_t flags;              /**< BOX_MESH_NODE_RANDOM, BOX_MESH_NODE_DETAIL */
} box_mg_kind_t;

/** A value of the cache */
typedef struct box_mg_entry_t {
    uint64_t hash;               /**< Content hash of the node of the value */
    box_mg_value_t *value;       /**< The value, with a reference of the cache */
    int64_t bytes;               /**< Bytes of the value */
    struct box_mg_entry_t *prev; /**< Entry used before this one, NULL for the first */
    struct box_mg_entry_t *next; /**< Entry used after this one, NULL for the last */
} box_mg_entry_t;

/** The value delivered for an output node, which the MeshGraph shapes naming it draw */
typedef struct box_mg_output_t {
    box_mg_value_t *value;       /**< The delivered Mesh of level 0, NULL before the first */
    uint64_t hash;               /**< Content hash of the delivered levels, of the value alone
                                  *   without levels of detail, 0 without one */
    int32_t levels;              /**< Levels of detail delivered, 1 without levels */
    box_mg_value_t *lods[BOX_LOD_LEVELS_MAX]; /**< The Mesh of each level after 0, NULL for
                                  *   the first entry and the levels not delivered */
    uint64_t lod_hashes[BOX_LOD_LEVELS_MAX]; /**< Content hash of the node of each level,
                                  *   the first of level 0 */
    ecs_vec_t users;             /**< ecs_entity_t, the shapes whose graph names the node as
                                  *   their output */
} box_mg_output_t;

/** The build state of an entity that owns a MeshGraph, the private component
 * MeshGraphRecord that comes with MeshGraph. It is sparse, so a pointer to it stays valid while
 * the entity moves between tables, and instances do not inherit it. */
typedef struct box_mg_record_t {
    ecs_entity_t entity;         /**< The shape entity, 0 before its MeshGraph is set and after
                                  *   it is removed */
    ecs_entity_t output;         /**< Output node of the record, whose box_mg_output_t it uses */
    int32_t levels;              /**< Levels of detail it builds, 1 to BOX_LOD_LEVELS_MAX */
    ecs_vec_t reached;           /**< ecs_entity_t, the entities the last build reached */
    bool dirty;                  /**< The graph builds at the next build */
    bool waiting;                /**< The last build waited for a node without a node
                                  *   component, the next build fails unless it got one */
    bool held;                   /**< The last build waited for a source that is loading; a
                                  *   change of the source builds it again */
    bool queued;                 /**< The record is in the dirty list */
    int32_t submitted;           /**< Generation of the last evaluation requested */
    struct box_mg_plan_t *flight; /**< Plan evaluating the record, NULL when none is in flight;
                                  *   a record changed meanwhile builds after it completes */
    int32_t flight_target;       /**< Index of the target of the record in flight */
    int32_t delivered;           /**< Generation of the delivered mesh, whose sizes and
                                  *   revision are in MeshGraphStatus */
} box_mg_record_t;

/** The record of a MeshGraph shape as a component */
typedef box_mg_record_t MeshGraphRecord;

/** Component id of MeshGraphRecord */
extern ECS_COMPONENT_DECLARE(MeshGraphRecord);

/** The state of the mesh graphs of a world */
typedef struct box_mesh_graphs_t {
    ecs_vec_t kinds;             /**< box_mg_kind_t*, by id - 1 */
    ecs_map_t kind_index;        /**< Component to kind id */
    ecs_map_t outputs;           /**< Output node to box_mg_output_t* */
    ecs_map_t reached;           /**< Entity to the ecs_vec_t of the entities of the records
                                  *   that reached it, once per time they reached it */
    ecs_vec_t dirty;             /**< ecs_entity_t, the records the next build builds */
    ecs_map_t cache;             /**< Hash to box_mg_entry_t* */
    int64_t cache_bytes;         /**< Bytes of the values of the cache */
    box_mg_entry_t *lru_first;   /**< Least recently used entry of the cache */
    box_mg_entry_t *lru_last;    /**< Most recently used entry of the cache */
    box_job_group_t jobs;        /**< Job group of the evaluations */
    box_mesh_graph_stats_t stats; /**< Counters */
} box_mesh_graphs_t;

/** A node of a plan */
typedef struct box_mg_node_t {
    char *name;                  /**< Path of the node entity, for errors */
    box_mesh_node_eval_t eval;   /**< Computes the value, NULL for a source */
    void *params;                /**< Snapshot of the node component, owned */
    uint64_t hash;               /**< Content hash */
    MeshValueType type;          /**< Type of the value */
    int32_t link;                /**< First input in the links of the plan */
    int32_t counts[BOX_MESH_NODE_INPUTS]; /**< Inputs of each port in the links */
    box_mg_value_t *value;       /**< The value, with a reference of the plan, NULL until it
                                  *   is evaluated */
    bool needed;                 /**< A target needs the value */
    bool computed;               /**< The plan computed the value, so the cache takes it */
    int32_t component;           /**< Component of the plan the node is evaluated in, -1 for
                                  *   a node the plan does not evaluate */
    char *error;                 /**< Why the evaluation failed, NULL while it did not */
} box_mg_node_t;

/** A record whose output a plan evaluates */
typedef struct box_mg_target_t {
    ecs_entity_t entity;         /**< The shape entity */
    ecs_entity_t output;         /**< The output node it requested */
    int32_t nodes[BOX_LOD_LEVELS_MAX]; /**< Index of its output node in the plan per level */
    int32_t levels;              /**< Levels of detail it requested */
    int32_t generation;          /**< Generation of the request */
    int32_t component;           /**< Component of the plan that evaluates it */
    bool dropped;                /**< The record no longer waits for it */
} box_mg_target_t;

/** Nodes to evaluate, the context of a job */
typedef struct box_mg_plan_t {
    ecs_vec_t nodes;             /**< box_mg_node_t, inputs before the nodes that read them */
    ecs_vec_t links;             /**< int32_t, the input nodes of the ports of every node */
    ecs_map_t by_hash;           /**< Hash to index + 1 of a node */
    ecs_vec_t targets;           /**< box_mg_target_t */
    int32_t components;          /**< Connected components of the nodes it evaluates, each
                                  *   evaluated by its own job */
    int32_t *live;               /**< Targets of each component a record still waits for,
                                  *   guarded by lock */
    ecs_os_mutex_t lock;         /**< Guards live, 0 before the plan is partitioned */
    int32_t jobs;                /**< Jobs of the plan whose context was not freed */
} box_mg_plan_t;

/** Get the state of the mesh graphs of a world.
 *
 * @param world The world
 * @return The state, NULL without box.mesh
 */
box_mesh_graphs_t* box_mesh_graphs_get(
    const ecs_world_t *world);

/** Find the kind of a node component.
 *
 * @param g The state
 * @param component The component
 * @return The kind, NULL when the component is not a node kind
 */
box_mg_kind_t* box_mesh_kind_of(
    const box_mesh_graphs_t *g,
    ecs_entity_t component);

/** Get a kind by id.
 *
 * @param g The state
 * @param id The id
 * @return The kind, NULL for an unknown id
 */
box_mg_kind_t* box_mesh_kind(
    const box_mesh_graphs_t *g,
    int32_t id);

/** Get the record of a MeshGraph shape.
 *
 * @param world The world or a stage
 * @param e The shape entity
 * @return The record, NULL when the entity is not alive or has no MeshGraph set
 */
box_mg_record_t* box_mesh_graph_record(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Mark a record dirty and add it to the dirty list, so the next build builds it.
 *
 * @param g The state
 * @param r The record
 */
void box_mesh_graph_dirty(
    box_mesh_graphs_t *g,
    box_mg_record_t *r);

/** Add a record to the dirty list once, so the next build looks at it.
 *
 * @param g The state
 * @param r The record
 */
void box_mesh_graph_queue(
    box_mesh_graphs_t *g,
    box_mg_record_t *r);

/** Mark the records that reached an entity, so they build again; 0 marks every record.
 *
 * @param world The world
 * @param g The state
 * @param e The entity
 */
void box_mesh_graphs_touch(
    const ecs_world_t *world,
    box_mesh_graphs_t *g,
    ecs_entity_t e);

/** Initialize a plan.
 *
 * @param plan The plan
 */
void box_mg_plan_init(
    box_mg_plan_t *plan);

/** Free what a plan owns and drop its references.
 *
 * @param plan The plan
 */
void box_mg_plan_fini(
    box_mg_plan_t *plan);

/** Outcome of the walk of a graph into a plan */
typedef enum box_mg_walk_t {
    BOX_MG_WALK_OK = 0,      /**< The output is a node of the plan */
    BOX_MG_WALK_WAIT = 1,    /**< A node has no node component or a source misses its data */
    BOX_MG_WALK_HOLD = 2,    /**< A source is loading */
    BOX_MG_WALK_ERROR = 3    /**< The graph is invalid, the error says why */
} box_mg_walk_t;

/** Walk a graph from its output into a plan for consecutive levels of detail, dedupe its
 * nodes by hash and look them up in the cache. Each node entity is read, snapshot and captured
 * once for every level.
 *
 * @param world The world
 * @param g The state
 * @param plan The plan
 * @param graph Name of the graph in errors
 * @param output The output node
 * @param wait Wait for a node without a node component instead of failing
 * @param first The level of detail of the first level, 0 for full detail
 * @param levels Number of levels, 1 to BOX_LOD_LEVELS_MAX
 * @param reached Receives the entities the walk reached, NULL for none
 * @param nodes Receives the index of the output in the plan for each level
 * @param error Receives why it failed, freed with ecs_os_free
 * @return The outcome
 */
box_mg_walk_t box_mg_plan_walk(
    const ecs_world_t *world,
    box_mesh_graphs_t *g,
    box_mg_plan_t *plan,
    const char *graph,
    ecs_entity_t output,
    bool wait,
    int32_t first,
    int32_t levels,
    ecs_vec_t *reached,
    int32_t *nodes,
    char **error);

/** Mark the nodes the targets need: a target, and the inputs of a needed node without a value.
 *
 * @param plan The plan
 * @param node A target node
 */
void box_mg_plan_need(
    box_mg_plan_t *plan,
    int32_t node);

/** Split the nodes a plan evaluates into connected components, which evaluate independently,
 * and assign each target the component of its output nodes.
 *
 * @param plan The plan, with its targets
 * @return Number of components
 */
int32_t box_mg_plan_partition(
    box_mg_plan_t *plan);

/** Drop a target its record no longer waits for; a component whose targets are all dropped
 * stops evaluating between nodes.
 *
 * @param plan The plan, partitioned
 * @param target Index of the target
 */
void box_mg_plan_drop(
    box_mg_plan_t *plan,
    int32_t target);

/** Evaluate the needed nodes of a plan without a value, on any thread.
 *
 * @param plan The plan
 * @param component The component to evaluate, -1 for every needed node
 */
void box_mg_plan_eval(
    box_mg_plan_t *plan,
    int32_t component);

/** Take the values a plan computed into the cache, as the values of the cache when it had
 * them already, then evict values over the budget.
 *
 * @param world The world
 * @param g The state
 * @param plan The plan
 * @param component The component whose values to take, -1 for every node
 */
void box_mg_plan_cache(
    const ecs_world_t *world,
    box_mesh_graphs_t *g,
    box_mg_plan_t *plan,
    int32_t component);

/** Mark an entry of the cache as the most recently used.
 *
 * @param g The state
 * @param entry The entry, in the cache
 */
void box_mg_cache_touch(
    box_mesh_graphs_t *g,
    box_mg_entry_t *entry);

/** Evict unused values of the cache while it holds more than its budget.
 *
 * @param world The world
 * @param g The state
 */
void box_mg_cache_trim(
    const ecs_world_t *world,
    box_mesh_graphs_t *g);

/** Free every value of the cache.
 *
 * @param g The state
 */
void box_mg_cache_fini(
    box_mesh_graphs_t *g);

/** Submit the plans of the records that changed: build them, check them and evaluate them.
 *
 * @param world The world or a stage
 * @param g The state
 */
void box_mesh_graphs_build(
    ecs_world_t *world,
    box_mesh_graphs_t *g);

/** Write the status of a record.
 *
 * @param world The world or a stage
 * @param r The record
 * @param state The state
 * @param error Why it failed, NULL unless state is LoadFailed
 */
void box_mesh_graph_status(
    ecs_world_t *world,
    const box_mg_record_t *r,
    LoadState state,
    const char *error);

/** Find the output record of a node, adding it when there is none.
 *
 * @param g The state
 * @param node The output node
 * @return The output record
 */
box_mg_output_t* box_mesh_graph_output(
    box_mesh_graphs_t *g,
    ecs_entity_t node);

/** Forget the entities a record reached.
 *
 * @param g The state
 * @param r The record
 */
void box_mesh_graph_unreach(
    box_mesh_graphs_t *g,
    box_mg_record_t *r);

/** Give the shapes that name an output its new values: the delivered values of the output,
 * and a MeshGraph set on each shape so the shape resolves them.
 *
 * @param world The world
 * @param g The state
 * @param output The output node
 * @param values The value of each level of detail, a reference is taken
 * @param hashes The content hash of each value
 * @param levels Number of levels, 1 without levels of detail
 */
void box_mesh_graph_deliver(
    ecs_world_t *world,
    box_mesh_graphs_t *g,
    ecs_entity_t output,
    box_mg_value_t *const *values,
    const uint64_t *hashes,
    int32_t levels);

/** Copy the delivered values of an output into another, taking references.
 *
 * @param dst The output that receives them, without values
 * @param src The output
 */
void box_mesh_graph_output_copy(
    box_mg_output_t *dst,
    const box_mg_output_t *src);

/** Drop the delivered values of an output.
 *
 * @param out The output
 */
void box_mesh_graph_output_clear(
    box_mg_output_t *out);

/** Combine the hashes of the levels of detail of an output into the hash of the output: the
 * hash of level 0 alone without levels.
 *
 * @param hashes The hash of each level
 * @param levels Number of levels
 * @return The hash
 */
uint64_t box_mesh_graph_levels_hash(
    const uint64_t *hashes,
    int32_t levels);

/** Add bytes to a 64 bit hash.
 *
 * @param hash The hash so far
 * @param data The bytes
 * @param size Number of bytes
 * @return The hash with the bytes
 */
uint64_t box_mg_hash(
    uint64_t hash,
    const void *data,
    int64_t size);

/** Add the content of a value to a 64 bit hash.
 *
 * @param hash The hash so far
 * @param value The value
 * @return The hash with the value
 */
uint64_t box_mg_value_hash(
    uint64_t hash,
    const box_mg_value_t *value);

/** Get the bytes of the arrays of a value.
 *
 * @param value The value
 * @return The bytes
 */
int64_t box_mg_value_bytes(
    const box_mg_value_t *value);

/** Find the attributes of a destination with the names of the attributes of a source, so a
 * loop that copies them per element looks each one up once.
 *
 * @param dst The attributes of the destination
 * @param dst_count Number of attributes of the destination
 * @param src The attributes of the source
 * @param src_count Number of attributes of the source
 * @param out Receives the values of the destination per attribute of the source, NULL for
 * one the destination does not have
 */
void box_mg_attrs_map(
    const box_mg_attr_t *dst,
    int32_t dst_count,
    const box_mg_attr_t *src,
    int32_t src_count,
    float **out);

/** Find the 16 data channels, data.0 to data.15, among attributes.
 *
 * @param attrs The attributes
 * @param count Number of attributes
 * @param data Receives the values of each channel, NULL for a channel it does not have
 */
void box_mg_data_find(
    const box_mg_attr_t *attrs,
    int32_t count,
    float **data);

/** Add data channels to a mesh, one value per vertex, and find all 16.
 *
 * @param m The mesh, with its vertices
 * @param first First channel to add
 * @param count Number of channels to add
 * @param data Receives the values of each channel, NULL for a channel it does not have
 */
void box_mg_mesh_data_add(
    box_mg_mesh_t *m,
    int32_t first,
    int32_t count,
    float **data);

/** Make the data channels of a mesh that it has its own, to write them.
 *
 * @param m The mesh
 * @param first First channel
 * @param count Number of channels
 * @param data Receives the values of each channel, NULL for a channel it does not have
 */
void box_mg_mesh_data_unique(
    box_mg_mesh_t *m,
    int32_t first,
    int32_t count,
    float **data);

/** Copy a value into another value, which shares the columns of the value: an evaluator that
 * changes a column of the copy calls box_mg_column_unique on it first, or writes it through
 * box_mg_attr_add or a resize, which do so.
 *
 * @param dst The value to replace
 * @param src The value
 */
void box_mg_value_share(
    box_mg_value_t *dst,
    const box_mg_value_t *src);

/** Copy a value into another value, which owns the copies of its columns.
 *
 * @param dst The value to replace
 * @param src The value
 */
void box_mg_value_copy(
    box_mg_value_t *dst,
    const box_mg_value_t *src);

/** The factor of a reduction per level of detail: a factor of a node, which 0 gives the
 * default of and a negative keeps at 1, to the power of the level.
 *
 * @param factor The factor of the node
 * @param fallback The factor for 0
 * @param level The level of detail
 * @return The factor of the level
 */
float box_mg_lod_factor(
    float factor,
    float fallback,
    int32_t level);

/** Apply the level of detail rule of a node kind to a snapshot of a node.
 *
 * @param rule The rule
 * @param node The snapshot
 * @param level The level of detail
 */
void box_mg_lod_rule_apply(
    const box_mesh_lod_rule_t *rule,
    void *node,
    int32_t level);

/** Name of a value type for errors.
 *
 * @param type The type
 * @return The name
 */
const char* box_mg_type_name(
    MeshValueType type);

/** State of the seeded random numbers of a node */
typedef struct box_mg_rand_t {
    uint64_t state;              /**< SplitMix64 state */
} box_mg_rand_t;

/** Seed a random sequence.
 *
 * @param rand The sequence
 * @param seed The seed of the node
 * @param stream Number that separates the sequences of one seed
 */
void box_mg_rand_seed(
    box_mg_rand_t *rand,
    int32_t seed,
    uint32_t stream);

/** Draw a float in 0..1, 1 excluded.
 *
 * @param rand The sequence
 * @return The float
 */
float box_mg_rand_float(
    box_mg_rand_t *rand);

/** Draw a float in -1..1.
 *
 * @param rand The sequence
 * @return The float
 */
float box_mg_rand_signed(
    box_mg_rand_t *rand);

/** Sine and cosine of an angle from IEEE operations only, the same on every platform.
 *
 * @param angle The angle in radians
 * @param sine Receives the sine
 * @param cosine Receives the cosine
 */
void box_mg_sincos(
    float angle,
    float *sine,
    float *cosine);

/** The rotation of euler angles in the order of Rotation (glm_euler_yxz), from box_mg_sincos.
 *
 * @param angles The angles in radians
 * @param out Receives the rotation
 */
void box_mg_euler(
    const vec3 angles,
    mat3 out);

/** Fix a scale of 0 to 1.
 *
 * @param in The scale
 * @param out Receives the scale without zeros
 */
void box_mg_scale(
    const vec3 in,
    vec3 out);

/** Turn a vector about a unit axis, from IEEE operations only.
 *
 * @param v The vector, turned in place
 * @param axis The unit axis
 * @param angle The angle in radians, counter-clockwise looking down the axis
 */
void box_mg_turn(
    vec3 v,
    const vec3 axis,
    float angle);

/** Fractal gradient noise of a point, about -1..1.
 *
 * @param p The point
 * @param octaves Octaves, 1 to 8
 * @param seed Seed of the noise
 * @return The noise
 */
float box_mg_noise(
    const vec3 p,
    int32_t octaves,
    int32_t seed);

/** First data channel of the WindSway data of the ancestors of a branch (data2 and data3, see
 * box_wind_sway_vertex), which Tube writes and Leaves and Needles pass on to Cards */
#define BOX_MG_SWAY_CHANNEL (8)

/** Pack the WindSway data of the branch of a curve as box_wind_sway_vertex does: its pivot (the
 * first point of the curve), its level (the level attribute at that point, 0 without one), the
 * pivots of its ancestors (the first points of its parent curves) and the stiffnesses of it and
 * of its ancestors (the radius at the base of each over that at the base of the stem it grows
 * from, 1 for a stem), with a flutter weight of 0.
 *
 * @param c The curves
 * @param level The level attribute of the curves, NULL for none
 * @param curve The curve
 * @param data0 Receives the pivot and level
 * @param data2 Receives the parent pivot and stiffnesses
 * @param data3 Receives the grandparent and great grandparent pivots
 */
void box_mg_curve_sway(
    const box_mg_curves_t *c,
    const float *level,
    int32_t curve,
    vec4 data0,
    vec4 data2,
    vec4 data3);

/** Compute the per point tangents and rotation minimizing normals of the curves of a value
 * from their positions.
 *
 * @param curves The curves
 */
void box_mg_curves_frames(
    box_mg_curves_t *curves);

/** Compute the tangents and rotation minimizing normals of a range of curves.
 *
 * @param curves The curves
 * @param from First curve
 * @param to Curve after the last
 */
void box_mg_curves_frames_range(
    box_mg_curves_t *curves,
    int32_t from,
    int32_t to);

/** A point sampled on a curve */
typedef struct box_mg_sample_t {
    vec3 position;               /**< Position */
    vec3 tangent;                /**< Unit tangent */
    vec3 normal;                 /**< Unit normal, perpendicular to the tangent */
    float radius;                /**< Radius */
    int32_t point;               /**< First point of the segment of the sample */
    float fraction;              /**< Fraction along the segment */
} box_mg_sample_t;

/** Sample a curve at a distance from its start.
 *
 * @param c The curves
 * @param first First point of the curve
 * @param count Points of the curve
 * @param lengths Length up to each point
 * @param distance The distance
 * @param out Receives the sample
 */
void box_mg_curve_sample(
    const box_mg_curves_t *c,
    int32_t first,
    int32_t count,
    const float *lengths,
    float distance,
    box_mg_sample_t *out);

/** Set the tip attribute of curves: 1 on the last point of every curve without children, 0
 * on the other points; added when there is room.
 *
 * @param curves The curves
 */
void box_mg_curves_tips(
    box_mg_curves_t *curves);

/** Compute the length of a curve up to each of its points.
 *
 * @param curves The curves
 * @param curve The curve
 * @param lengths Receives the length up to each point, the count of the curve
 * @return The length of the curve
 */
float box_mg_curve_lengths(
    const box_mg_curves_t *curves,
    int32_t curve,
    float *lengths);

/** Give every triangle of a mesh its own vertices with the face normal, attributes copied.
 *
 * @param mesh The mesh
 */
void box_mg_mesh_facet(
    box_mg_mesh_t *mesh);

/** Register the source node kinds: Shape, Mesh3 and Path.
 *
 * @param world The world
 */
void box_mesh_nodes_source_register(
    ecs_world_t *world);

/** Register the node kinds that change meshes: Transform, Merge, Detail, Displace and Normals.
 *
 * @param world The world
 */
void box_mesh_nodes_mesh_register(
    ecs_world_t *world);

/** Register the node kinds of curves and points: Tube, PointsOnCurves, PointsOnMesh and
 * InstanceOnPoints.
 *
 * @param world The world
 */
void box_mesh_nodes_curves_register(
    ecs_world_t *world);

/** Register the node kinds of branching curves: Stem, Branches and Prune.
 *
 * @param world The world
 */
void box_mesh_nodes_branch_register(
    ecs_world_t *world);

/** Register the node kinds of foliage: Leaves, Needles, Cards and Crown.
 *
 * @param world The world
 */
void box_mesh_nodes_foliage_register(
    ecs_world_t *world);

/** Register the MeshGraph shape and its observers.
 *
 * @param world The world
 */
void box_mesh_graph_shape_init(
    ecs_world_t *world);

#endif
