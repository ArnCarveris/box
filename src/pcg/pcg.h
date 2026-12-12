/**
 * @file pcg/pcg.h
 * @brief The evaluator of the placement grammar: programs compiled from rules, the elements
 * they derive, the ground they read and the instances they make, shared by pcg.Area and the
 * Scatter and PathPlace front ends.
 */

#ifndef BOX_PCG_PRIVATE_H
#define BOX_PCG_PRIVATE_H

#include "../world/world.h"

/** Depth of rules a derivation runs at most, which also ends a rule that emits itself */
#define BOX_PCG_DEPTH (8)

/** Candidates a scatter visits at most in one evaluation, beyond which it places nothing */
#define BOX_PCG_MAX_CANDIDATES (1 << 22)

/** Salts of the random values of an element; a production adds 16 times its index */
#define BOX_PCG_SALT_X (1u)
#define BOX_PCG_SALT_Z (2u)
#define BOX_PCG_SALT_PRIORITY (3u)
#define BOX_PCG_SALT_KEEP (4u)
#define BOX_PCG_SALT_MASK (5u)
#define BOX_PCG_SALT_ITEM (6u)
#define BOX_PCG_SALT_YAW (7u)
#define BOX_PCG_SALT_SCALE (8u)
#define BOX_PCG_SALT_KIND (9u)
#define BOX_PCG_SALT_WHEN (10u)
#define BOX_PCG_SALT_COUNT (11u)
#define BOX_PCG_SALT_ANGLE (12u)
#define BOX_PCG_SALT_RADIUS (13u)
#define BOX_PCG_SALT_CHOICE (14u)
#define BOX_PCG_SALT_ID (15u)

/** Outcomes of a candidate */
#define BOX_PCG_KEPT (0)
#define BOX_PCG_THINNED (1)
#define BOX_PCG_FILTERED (2)
#define BOX_PCG_AVOIDED (3)

/** Kinds of a production */
typedef enum box_pcg_op_t {
    BoxPcgScatter,             /**< Points over a region */
    BoxPcgCluster,             /**< Points around a point */
    BoxPcgPlace,               /**< An instance at a point */
    BoxPcgChoice               /**< One of several rules or prefabs */
} box_pcg_op_t;

/** The lattice of candidates of a scatter, fixed in the world */
typedef struct box_pcg_lattice_t {
    int32_t seed;              /**< Seed of the candidates */
    ScatterMode mode;          /**< How candidates spread */
    double lattice;            /**< Edge of a cell of the lattice */
    double spacing;            /**< Least distance between points */
    double jitter;             /**< Range of a candidate within its cell */
    double keep;               /**< Chance that a spaced candidate stays */
} box_pcg_lattice_t;

/** An element of a derivation: the region of the evaluation or a point */
typedef struct box_pcg_elem_t {
    uint64_t id;               /**< Id of the element */
    bool region;               /**< The region of the evaluation, else a point */
    double x;                  /**< Absolute X of a point */
    double z;                  /**< Absolute Z of a point */
    bool cell;                 /**< A point of a scatter, whose randoms are of its lattice cell */
    int32_t seed;              /**< Seed of the lattice of a point of a scatter */
    int64_t ix;                /**< Column of the lattice cell of a point of a scatter */
    int64_t iz;                /**< Row of the lattice cell of a point of a scatter */
} box_pcg_elem_t;

/** The ground of an evaluation: a terrain through its CPU queries or a plane */
typedef struct box_pcg_ground_t {
    ecs_world_t *world;        /**< The world */
    ecs_entity_t terrain;      /**< Terrain, 0 for the plane */
    double frame[3];           /**< World position of the origin of the frame of the terrain */
    double plane;              /**< Absolute Y of the plane without a terrain */
} box_pcg_ground_t;

/** The ground under a point, read on demand */
typedef struct box_pcg_sample_t {
    double x;                  /**< Absolute X */
    double z;                  /**< Absolute Z */
    double y;                  /**< Absolute Y of the ground */
    float height;              /**< Height of the terrain, 0 on a plane */
    vec3 normal;               /**< Unit normal, once read */
    float slope;               /**< Slope in degrees, once the normal is read */
    bool has_normal;           /**< Whether the normal was read */
} box_pcg_sample_t;

/** The signed distance to the shape of a region, negative inside */
typedef struct box_pcg_shape_t {
    TexAreaDistance d;         /**< The shape in world coordinates, its points owned */
    double bounds[4];          /**< Least x and z, greatest x and z */
    bool valid;                /**< Whether there is a shape */
} box_pcg_shape_t;

/** The prefabs a production places and how */
typedef struct box_pcg_place_t {
    PcgItem items[BOX_PCG_ITEMS]; /**< Prefabs and weights, weights at least 0 */
    float weight;              /**< Sum of the weights */
    float align;               /**< 0 upright, 1 along the normal */
    float yaw;                 /**< Random yaw range in degrees */
    float scale_min;           /**< Least scale */
    float scale_max;           /**< Greatest scale */
    float sink;                /**< Meters lowered into the ground */
} box_pcg_place_t;

/** The compiled pcg.When of a production */
typedef struct box_pcg_when_t {
    PcgRange slope;            /**< Degrees */
    PcgRange height;           /**< Meters */
    PcgRange edge;             /**< Meters inside the edge */
    PcgRange field_range;      /**< Range of the field channel */
    int32_t field;             /**< Channel of the masks, -1 for none */
    ecs_entity_t materials[BOX_PCG_MATERIALS]; /**< Materials, unused 0 */
    int32_t material_count;    /**< Materials used */
    float material_min;        /**< Least summed weight */
    float chance;              /**< Share kept */
} box_pcg_when_t;

/** What a production hands its elements to: a rule, else a prefab */
typedef struct box_pcg_emit_t {
    int32_t rule;              /**< Index of the rule, -1 for none */
    ecs_entity_t prefab;       /**< Prefab placed upright with a random yaw, 0 for none */
} box_pcg_emit_t;

struct box_pcg_eval_t;

/** A filter a front end adds to a scatter, after its pcg.When.
 *
 * @param ev The evaluation
 * @param ctx The ctx of the production
 * @param elem The candidate
 * @param g The ground under it
 * @return BOX_PCG_KEPT, BOX_PCG_FILTERED or BOX_PCG_AVOIDED
 */
typedef int32_t (*box_pcg_filter_t)(
    struct box_pcg_eval_t *ev,
    void *ctx,
    const box_pcg_elem_t *elem,
    box_pcg_sample_t *g);

/** A compiled production */
typedef struct box_pcg_prod_t {
    box_pcg_op_t op;           /**< What it does */
    int32_t index;             /**< Index in its rule, part of the ids it derives */
    ecs_entity_t entity;       /**< The production entity, 0 for a front end */
    bool has_when;             /**< Whether it has a condition */
    box_pcg_when_t when;       /**< The condition on what it emits */
    ecs_entity_t material;     /**< Material whose weight is its density, 0 for none */
    float density;             /**< Points per 100 square meters of a scatter */
    float spacing;             /**< Spacing of a scatter */
    ScatterMode mode;          /**< Mode of a scatter */
    int32_t seed;              /**< Seed mixed into that of a scatter */
    bool fixed_seed;           /**< The seed of a scatter is seed, not derived */
    int32_t count_min;         /**< Least points of a cluster */
    int32_t count_max;         /**< Greatest points of a cluster */
    float radius;              /**< Radius of a cluster */
    box_pcg_place_t place;     /**< Prefabs of a place, or of a scatter of a front end */
    box_pcg_emit_t options[BOX_PCG_OPTIONS]; /**< Options of a choice */
    float weights[BOX_PCG_OPTIONS]; /**< Weights of the options */
    int32_t option_count;      /**< Options of a choice */
    float option_weight;       /**< Sum of the weights of the options */
    box_pcg_emit_t emit;       /**< What a scatter, cluster or choice hands its elements to */
    box_pcg_filter_t filter;   /**< Filter of a front end, NULL for none */
    void *filter_ctx;          /**< Passed to filter */
} box_pcg_prod_t;

/** A compiled rule: a range of the productions of its program */
typedef struct box_pcg_rule_t {
    ecs_entity_t entity;       /**< The rule entity, 0 for a front end */
    int32_t first;             /**< First production */
    int32_t count;             /**< Productions */
    uint64_t key;              /**< Mixed into the id of the region it is started on, 0 for the
                                *   rule of the area */
} box_pcg_rule_t;

/** Productions compiled from rules, with what an evaluation needs to know of them */
typedef struct box_pcg_program_t {
    ecs_vec_t prods;           /**< box_pcg_prod_t */
    ecs_vec_t rules;           /**< box_pcg_rule_t, the first the root, -1 entity for none */
    ecs_vec_t starts;          /**< int32_t, the rules started on the region */
    uint64_t hash;             /**< Hash of the program */
    double margin;             /**< Meters beyond a chunk its derivations reach from */
    bool materials;            /**< Reads the materials of the ground */
    bool invalid;              /**< A rule or production could not be compiled */
} box_pcg_program_t;

/** An instance a derivation placed */
typedef struct box_pcg_placement_t {
    uint64_t id;               /**< Id of the instance */
    ecs_entity_t prefab;       /**< Its prefab */
    int32_t item;              /**< Index of the item of the production that placed it */
    char name[32];             /**< Name of its slot, empty for one named after its id */
    Position p;                /**< Position, absolute or in the space of the owner */
    Rotation r;                /**< Rotation */
    Scale s;                   /**< Scale */
} box_pcg_placement_t;

/** What an evaluation counted */
typedef struct box_pcg_stats_t {
    int32_t candidates;        /**< Candidates of scatters in the chunk */
    int32_t thinned;           /**< Removed by the density or the spacing */
    int32_t filtered;          /**< Removed by a condition or an unknown ground */
    int32_t avoided;           /**< Removed by the avoid of a front end */
} box_pcg_stats_t;

/** An evaluation of a program over a chunk */
typedef struct box_pcg_eval_t {
    ecs_world_t *world;        /**< The world */
    const box_pcg_program_t *program; /**< The program */
    box_pcg_ground_t ground;   /**< The ground */
    const box_pcg_shape_t *shape; /**< Shape of the region, NULL for none */
    double own[4];             /**< Chunk: placements whose X and Z are within it are kept */
    double rect[4];            /**< Chunk grown by the margin of the program */
    int32_t cap;               /**< Placements at most, 0 for no limit */
    int32_t depth;             /**< Depth of the rule being run */
    ecs_vec_t *out;            /**< box_pcg_placement_t */
    box_pcg_stats_t stats;     /**< Counts */
} box_pcg_eval_t;

/** Mix values into a 64-bit id.
 *
 * @param a The first value
 * @param b The second value
 * @param c The third value
 * @return The id
 */
uint64_t box_pcg_hash(
    uint64_t a,
    uint64_t b,
    uint64_t c);

/** Hash a lattice cell of a seed for a salt.
 *
 * @param seed The seed
 * @param ix Column of the cell
 * @param iz Row of the cell
 * @param salt What the value is for
 * @return The hash
 */
uint64_t box_pcg_cell_hash(
    int32_t seed,
    int64_t ix,
    int64_t iz,
    uint32_t salt);

/** Get a random value of an element in [0, 1).
 *
 * @param elem The element
 * @param salt What the value is for
 * @return The value
 */
double box_pcg_random(
    const box_pcg_elem_t *elem,
    uint32_t salt);

/** Prepare the lattice of a scatter.
 *
 * @param lat Receives the lattice
 * @param density Points per 100 square meters
 * @param spacing Least distance between points
 * @param mode How points spread
 * @param seed The seed
 * @return Whether the scatter places anything
 */
bool box_pcg_lattice_init(
    box_pcg_lattice_t *lat,
    float density,
    float spacing,
    ScatterMode mode,
    int32_t seed);

/** Get the candidate of a lattice cell in absolute X and Z.
 *
 * @param lat The lattice
 * @param ix Column of the cell
 * @param iz Row of the cell
 * @param out Receives X and Z
 */
void box_pcg_lattice_candidate(
    const box_pcg_lattice_t *lat,
    int64_t ix,
    int64_t iz,
    double out[2]);

/** Check that the candidate of a lattice cell is spaced from its neighbors and survives the
 * thinning of the density.
 *
 * @param lat The lattice
 * @param ix Column of the cell
 * @param iz Row of the cell
 * @param p The candidate
 * @return Whether it stays
 */
bool box_pcg_lattice_spaced(
    const box_pcg_lattice_t *lat,
    int64_t ix,
    int64_t iz,
    const double p[2]);

/** Get the point element of the candidate of a lattice cell, named by the cell and the lattice.
 *
 * @param lat The lattice
 * @param ix Column of the cell
 * @param iz Row of the cell
 * @param p The candidate
 * @param out Receives the element
 */
void box_pcg_lattice_elem(
    const box_pcg_lattice_t *lat,
    int64_t ix,
    int64_t iz,
    const double p[2],
    box_pcg_elem_t *out);

/** Find the terrain an entity places on: a Terrain entity, else none.
 *
 * @param world The world
 * @param e The entity
 * @return The terrain, 0 for none
 */
ecs_entity_t box_pcg_terrain(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Prepare the ground of an evaluation.
 *
 * @param world The world
 * @param terrain The terrain, 0 for a plane
 * @param plane Absolute Y of the plane
 * @param out Receives the ground
 */
void box_pcg_ground_init(
    ecs_world_t *world,
    ecs_entity_t terrain,
    double plane,
    box_pcg_ground_t *out);

/** Read the height of the ground under a point.
 *
 * @param g The ground
 * @param x Absolute X
 * @param z Absolute Z
 * @param out Receives the sample
 * @return Whether the ground there is known
 */
bool box_pcg_sample(
    const box_pcg_ground_t *g,
    double x,
    double z,
    box_pcg_sample_t *out);

/** Read the normal and slope of a sample when not read yet.
 *
 * @param g The ground
 * @param s The sample
 * @return Whether they are known
 */
bool box_pcg_sample_normal(
    const box_pcg_ground_t *g,
    box_pcg_sample_t *s);

/** Check whether the ground is resident over a rectangle, asking the terrain for it when not.
 *
 * @param g The ground
 * @param rect Absolute x0, z0, x1, z1
 * @param margin Meters around it that must be resident too
 * @param request Ask the terrain for what is missing
 * @return Whether it is, always on a plane
 */
bool box_pcg_ground_ready(
    const box_pcg_ground_t *g,
    const double rect[4],
    double margin,
    bool request);

/** Get the weight of a value in a range.
 *
 * @param r The range
 * @param v The value
 * @return The weight, 1 for a range that is not set
 */
float box_pcg_range_weight(
    const PcgRange *r,
    float v);

/** Measure the shape of an entity as a region.
 *
 * @param world The world
 * @param shape The entity with a Path2D, Path3D, Ellipse or Rectangle
 * @param width Meters across the band along an outline, 0 for the shape itself
 * @param out Receives the shape, released with box_pcg_shape_fini
 * @return Whether the entity has a shape
 */
bool box_pcg_shape_init(
    const ecs_world_t *world,
    ecs_entity_t shape,
    float width,
    box_pcg_shape_t *out);

/** Free a shape.
 *
 * @param s The shape
 */
void box_pcg_shape_fini(
    box_pcg_shape_t *s);

/** Get the signed distance to a shape, negative inside.
 *
 * @param s The shape
 * @param x Absolute X
 * @param z Absolute Z
 * @return The distance in meters
 */
double box_pcg_shape_distance(
    const box_pcg_shape_t *s,
    double x,
    double z);

/** Hash a shape.
 *
 * @param s The shape
 * @param h The running hash
 * @return The hash
 */
uint64_t box_pcg_shape_hash(
    const box_pcg_shape_t *s,
    uint64_t h);

/** Initialize a program without rules.
 *
 * @param p The program
 */
void box_pcg_program_init(
    box_pcg_program_t *p);

/** Free a program.
 *
 * @param p The program
 */
void box_pcg_program_fini(
    box_pcg_program_t *p);

/** Add a rule to a program.
 *
 * @param p The program
 * @param entity The rule entity, 0 for a front end
 * @param key Mixed into the id of the region it starts on
 * @return The rule, whose first is the index its productions start at
 */
box_pcg_rule_t* box_pcg_program_rule(
    box_pcg_program_t *p,
    ecs_entity_t entity,
    uint64_t key);

/** Add a production to the last rule of a program, zeroed but for its index and op.
 *
 * @param p The program
 * @param op What it does
 * @return The production
 */
box_pcg_prod_t* box_pcg_program_prod(
    box_pcg_program_t *p,
    box_pcg_op_t op);

/** Fill the prefabs of a production placed by a pcg.Place or the items of a front end.
 *
 * @param out The prefabs
 * @param items The items
 * @param count Number of items
 * @param align 0 upright, 1 along the normal
 * @param yaw Random yaw range
 * @param scale_min Least scale
 * @param scale_max Greatest scale
 * @param sink Meters into the ground
 */
void box_pcg_place_init(
    box_pcg_place_t *out,
    const PcgItem *items,
    int32_t count,
    float align,
    float yaw,
    float scale_min,
    float scale_max,
    float sink);

/** Compute the margin, the needs and the hash of a program whose rules are complete.
 *
 * @param p The program
 */
void box_pcg_program_finish(
    box_pcg_program_t *p);

/** Compile the rules a pcg.Area starts: its rule, and with materials the productions bound to
 * the TerrainMaterials.
 *
 * @param world The world
 * @param area The pcg.Area
 * @param out Receives the program, initialized
 */
void box_pcg_compile(
    const ecs_world_t *world,
    const PcgArea *area,
    box_pcg_program_t *out);

/** Prepare an evaluation.
 *
 * @param ev Receives the evaluation
 * @param world The world
 * @param program The program
 * @param ground The ground
 * @param own The chunk: x0, z0, x1, z1, x1 and z1 excluded
 * @param out Receives box_pcg_placement_t
 */
void box_pcg_eval_init(
    box_pcg_eval_t *ev,
    ecs_world_t *world,
    const box_pcg_program_t *program,
    const box_pcg_ground_t *ground,
    const double own[4],
    ecs_vec_t *out);

/** Run the rules started on the region of an evaluation.
 *
 * @param ev The evaluation
 * @param seed Seed of the region
 */
void box_pcg_eval_run(
    box_pcg_eval_t *ev,
    int32_t seed);

/** Evaluate the outcome of a candidate of a scatter production, without placing it.
 *
 * @param ev The evaluation
 * @param prod The scatter
 * @param lat Its lattice
 * @param ix Column of the cell
 * @param iz Row of the cell
 * @param p The candidate
 * @param elem Receives the point
 * @param g Receives its ground
 * @return BOX_PCG_KEPT, BOX_PCG_THINNED, BOX_PCG_FILTERED or BOX_PCG_AVOIDED
 */
int32_t box_pcg_scatter_accept(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_lattice_t *lat,
    int64_t ix,
    int64_t iz,
    const double p[2],
    box_pcg_elem_t *elem,
    box_pcg_sample_t *g);

/** Order placements by id.
 *
 * @param placements The box_pcg_placement_t
 */
void box_pcg_placements_sort(
    ecs_vec_t *placements);

/** The instances of a front end placed as roots, by id */
typedef struct box_pcg_roots_t {
    ecs_vec_t ids;             /**< uint64_t, increasing */
    ecs_vec_t entities;        /**< ecs_entity_t, by ids */
    ecs_vec_t prefabs;         /**< ecs_entity_t, the prefab of each */
} box_pcg_roots_t;

/** Initialize a set of root instances.
 *
 * @param r The set
 */
void box_pcg_roots_init(
    box_pcg_roots_t *r);

/** Free a set of root instances, without deleting them.
 *
 * @param r The set
 */
void box_pcg_roots_fini(
    box_pcg_roots_t *r);

/** Delete the root instances that are still alive and empty the set.
 *
 * @param world The world
 * @param r The set
 */
void box_pcg_roots_clear(
    ecs_world_t *world,
    box_pcg_roots_t *r);

/** Make the root instances of placements by id: keep those whose id and prefab stay, moving
 * them when their place changed, create the new ones in bulk and delete the rest.
 *
 * @param world The world
 * @param r The set, replaced
 * @param placements The box_pcg_placement_t, absolute, new ones created in their order
 * @param spatial_ignore Add SpatialIgnore to new instances
 * @param create_ms Receives the milliseconds of creation
 * @param delete_ms Receives the milliseconds of deletion
 */
void box_pcg_roots_apply(
    ecs_world_t *world,
    box_pcg_roots_t *r,
    const ecs_vec_t *placements,
    bool spatial_ignore,
    float *create_ms,
    float *delete_ms);

/** Whether a script declares an entity, which keeps its overrides when its slot goes.
 *
 * @param world The world
 * @param e The entity
 * @return Whether it does
 */
bool box_pcg_declared(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Take an instance out of its slot: delete it, or when a script declares it take away what the
 * engine gave it: its IsA, the tag and the children it did not declare.
 *
 * @param world The world
 * @param e The instance
 * @param tag The tag of the instances
 */
void box_pcg_release(
    ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t tag);

/** Name the slot of a placement after its id.
 *
 * @param id The id
 * @param out Receives the name
 */
void box_pcg_slot_name(
    uint64_t id,
    char out[32]);

/** Make the named children of an owner from placements: adopt the child of the name of a slot,
 * give it its prefab, the tag and its place when they changed, create the missing ones.
 *
 * @param world The world
 * @param owner The parent of the instances
 * @param tag The tag of the instances
 * @param placements The box_pcg_placement_t
 * @param offset Subtracted from the positions of the placements
 * @param out Receives the instances, appended
 * @return Instances created
 */
int32_t box_pcg_named_apply(
    ecs_world_t *world,
    ecs_entity_t owner,
    ecs_entity_t tag,
    const ecs_vec_t *placements,
    const double offset[3],
    ecs_vec_t *out);

/** Evaluate the instances of a PathPlace along its path.
 *
 * @param world The world
 * @param e The PathPlace entity
 * @param config The PathPlace
 * @param refresh Evaluated for a change of the terrains only: the ground is not asked for
 * @param out Receives box_pcg_placement_t named after their slots, in the space of e
 * @param status Receives the counts
 * @return Whether it finished, false while it waits for the ground
 */
bool box_pcg_along(
    ecs_world_t *world,
    ecs_entity_t e,
    const PathPlace *config,
    bool refresh,
    ecs_vec_t *out,
    PathPlaceStatus *status);

/** Register the components of box.world.pcg and the system that evaluates pcg.Area.
 *
 * @param world The world, in the scope of box.world
 */
void box_world_pcg_import(
    ecs_world_t *world);

#endif
