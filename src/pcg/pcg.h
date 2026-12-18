/**
 * @file pcg/pcg.h
 * @brief The evaluator of the placement grammar: programs compiled from rules, the elements
 * they derive, the ground they read and the instances they make, shared by pcg.Area and the
 * Scatter and PathPlace front ends.
 */

#ifndef BOX_PCG_PRIVATE_H
#define BOX_PCG_PRIVATE_H

#include "../world/world.h"
#include "../terrain/terrain.h"

/** One weighted choice of a prefab */
typedef struct box_pcg_weight_t {
    ecs_entity_t prefab;        /**< Prefab to instantiate */
    float weight;               /**< Relative selection weight */
} box_pcg_weight_t;

/** Resolve a typed emission to its entity or template.
 *
 * @param value Component value
 * @return Target entity
 */
static inline ecs_entity_t pcg_target(
    ecs_value_t value)
{
    return value.type == ecs_id(ecs_entity_t) && value.ptr
        ? *(ecs_entity_t*)value.ptr : value.type;
}

/** Register the procedural model interfaces and script functions.
 *
 * @param world The world
 */
void box_pcg_model_import(
    ecs_world_t *world);

/** Check whether a template derives from an interface.
 *
 * @param world The world
 * @param type Component type
 * @param base Base component type
 * @return True for a matching type
 */
bool box_pcg_derived(
    const ecs_world_t *world,
    ecs_entity_t type,
    ecs_entity_t base);

/** Apply a prefab or template value and its interface arguments to an entity.
 *
 * @param world The world
 * @param e Entity to inspect
 * @param type Component type
 * @param value Component value
 * @param interface Interface implemented by the template
 * @param args Arguments supplied to the template
 */
void box_pcg_instantiate(
    ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t type,
    ecs_value_t value,
    ecs_entity_t interface,
    const void *args);

/** Sample the water at a world position.
 *
 * @param world The world
 * @param position World position to sample
 * @param level Receives the water level when requested
 * @return Water depth
 */
float box_pcg_water_sample(
    ecs_world_t *world,
    vec3 position,
    double *level);

/** Measure distance to the closest instance of a type.
 *
 * @param world The world
 * @param type Component type
 * @param skip Entity to exclude
 * @param x Horizontal X coordinate
 * @param z Horizontal Z coordinate
 * @return Horizontal distance
 */
float box_pcg_distance(
    const ecs_world_t *world,
    ecs_entity_t type,
    ecs_entity_t skip,
    float x,
    float z);

/** Depth of rules a derivation runs at most, which also ends a rule that emits itself */
#define BOX_PCG_DEPTH (8)

/** Candidates a scatter visits at most in one evaluation, beyond which it places nothing */
#define BOX_PCG_MAX_CANDIDATES (1 << 22)

/** Kinds the relations of all areas measure at most */
#define BOX_PCG_KINDS (64)

/** Depth of the strata of relations at most */
#define BOX_PCG_STRATA (8)

/** Stratum limit of an evaluation that runs every production */
#define BOX_PCG_ALL (1 << 30)

/** Roads a pcg.Lots runs along at most */
#define BOX_PCG_ROADS (8)

/** Lots a pcg.Lots makes at most */
#define BOX_PCG_LOTS_MAX (1024)

/** Instances a pcg.Along places on one element at most */
#define BOX_PCG_ALONG_STEPS (4096)

/** Stages of an evaluation: the dressing, the layout, and for an area placed on the GPU the
 * layout with the instances of its regions, which the GPU grounds */
#define BOX_PCG_DRESSING (0)
#define BOX_PCG_LAYOUT (1)
#define BOX_PCG_REGIONS (2)

/** Salt of the id of a gate */
#define BOX_PCG_GATE_KEY (0x6A7Eull)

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
#define BOX_PCG_SALT_RANK (17u)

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
    BoxPcgChoice,              /**< One of several rules or prefabs */
    BoxPcgBand,                /**< The part of a region between two distances from its edge */
    BoxPcgAlong,               /**< Instances along the edges of a region */
    BoxPcgLots,                /**< Rectangles along the frontage of roads */
    BoxPcgSplit,               /**< Parts of a rectangle along an axis */
    BoxPcgInset,               /**< A region shrunk by a margin */
    BoxPcgStamp,               /**< A terrain area of the layout */
    BoxPcgGrade,               /**< A terrain modifier of the layout */

    BoxPcgNone                 /**< Nothing, for a production that is skipped */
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

/** Kinds of a region */
#define BOX_PCG_REGION_AREA (0)
#define BOX_PCG_REGION_RECT (1)

/** A region a production derived: the region of the evaluation or an oriented rectangle, of
 * which the part from from to to meters inside its edge */
typedef struct box_pcg_region_t {
    int32_t kind;              /**< BOX_PCG_REGION_AREA or BOX_PCG_REGION_RECT */
    double c[2];               /**< Absolute X and Z of the middle of a rectangle */
    double u[2];               /**< Unit axis of a rectangle along its front edge */
    double v[2];               /**< Unit axis of a rectangle from its front edge to its back */
    double h[2];               /**< Half sizes of a rectangle along u and v */
    double from;               /**< Meters inside the edge where the region starts */
    double to;                 /**< Meters inside the edge where it ends */
    double bounds[4];          /**< Absolute least x and z, greatest x and z */
} box_pcg_region_t;

/** An element of a derivation: a region or a point */
typedef struct box_pcg_elem_t {
    uint64_t id;               /**< Id of the element */
    bool region;               /**< A region, else a point */
    const box_pcg_region_t *in; /**< The region it is, or a point lies in, NULL for the region of
                                *   the evaluation */
    double x;                  /**< Absolute X of a point */
    double z;                  /**< Absolute Z of a point */
    bool cell;                 /**< A point of a scatter, whose randoms are of its lattice cell */
    int32_t seed;              /**< Seed of the lattice of a point of a scatter */
    int64_t ix;                /**< Column of the lattice cell of a point of a scatter */
    int64_t iz;                /**< Row of the lattice cell of a point of a scatter */
    uint64_t origin;           /**< Id of the candidate of a group it derives from, 0 for none */
    int32_t rank;              /**< Rank in its group of the production of the origin */
} box_pcg_elem_t;

/** The ground of an evaluation on the CPU: a plane */
typedef struct box_pcg_ground_t {
    box_terrain_sampler_t *sampler; /**< Sampler for the selected terrain */
    double plane;              /**< Absolute Y of the plane */
} box_pcg_ground_t;

/** The ground under a point */
typedef struct box_pcg_sample_t {
    double x;                  /**< Absolute X */
    double z;                  /**< Absolute Z */
    double y;                  /**< Absolute Y of the ground */
    float height;              /**< Height above the plane, 0 */
    vec3 normal;               /**< Unit normal, up */
    float slope;               /**< Slope in degrees, 0 */
} box_pcg_sample_t;

/** The signed distance to the shape of a region, negative inside */
typedef struct box_pcg_shape_t {
    TexAreaDistance d;         /**< The shape in world coordinates, its points owned */
    double bounds[4];          /**< Least x and z, greatest x and z */
    bool valid;                /**< Whether there is a shape */
} box_pcg_shape_t;

/** The prefabs a production places and how */
typedef struct box_pcg_place_t {
    box_pcg_weight_t items[BOX_PCG_ITEMS]; /**< Prefabs and weights, weights at least 0 */
    float weight;              /**< Sum of the weights */
    float align;               /**< 0 upright, 1 along the normal */
    float yaw;                 /**< Random yaw range in degrees */
    float scale_min;           /**< Least scale */
    float scale_max;           /**< Greatest scale */
    float sink;                /**< Meters lowered into the ground */
    ecs_entity_t kinds[BOX_PCG_PLACE_KINDS]; /**< Kind tags added to the instances, unused 0 */
    uint64_t item_kinds[BOX_PCG_ITEMS]; /**< Kinds of the instances of each item, by link */
} box_pcg_place_t;

/** A compiled relation of a pcg.When */
typedef struct box_pcg_relation_t {
    ecs_entity_t kind;         /**< The kind entity */
    float min;                 /**< Least distance, 0 for none */
    float max;                 /**< Greatest distance, 0 for none */
    float fade;                /**< Meters past a limit over which the weight fades */
    int32_t slot;              /**< Index among the relations of the program */
    int32_t index;             /**< Index of the kind in the link, -1 for none */
    bool group;                /**< The kind is placed in the group of the production */
} box_pcg_relation_t;

/** The compiled pcg.When of a production */
typedef struct box_pcg_when_t {
    bool check_water;           /**< Whether to test the water distance */
    PcgRange water;             /**< Accepted water distance range */
    bool claims;                /**< Reject points in occupied space */
    ecs_entity_t within;        /**< Shape that must contain the point */
    PcgRange slope;            /**< Degrees */
    PcgRange height;           /**< Meters */
    PcgRange edge;             /**< Meters inside the edge */
    PcgRange field_range;      /**< Range of the field channel */
    int32_t field;             /**< Channel of the masks, -1 for none */
    ecs_entity_t materials[BOX_PCG_MATERIALS]; /**< Materials, unused 0 */
    int32_t material_count;    /**< Materials used */
    float material_min;        /**< Least summed weight */
    float chance;              /**< Share kept */
    box_pcg_relation_t relations[BOX_PCG_RELATIONS]; /**< Distances to kinds */
    int32_t relation_count;    /**< Relations used */
    ecs_entity_t tiles;        /**< TileTerrain whose kinds filter, 0 for none */
    ecs_entity_t kinds[8];     /**< TileKind textures a point must stand on, unused 0 */
    ecs_entity_t exclude_kinds[8]; /**< TileKind textures a point may not stand on, unused 0 */
    float kind_edge;           /**< Meters of the fade around the tiles that pass */
} box_pcg_when_t;

/** What a production hands its elements to: a rule, else a prefab */
typedef struct box_pcg_emit_t {
    int32_t rule;              /**< Index of the rule, -1 for none */
    ecs_entity_t prefab;       /**< Prefab placed upright with a random yaw, 0 for none */
    uint64_t kinds;            /**< Kinds of the instances of the prefab, by link */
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
    PcgPlacement placement;     /**< Placement settings of the production */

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
    float range;               /**< Meters from a focus a scatter places within, 0 for none */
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
    int32_t stratum;           /**< Stratum of its relations, by link, 0 without */
    int32_t group;             /**< Group thinned together, by link, -1 for none */
    int32_t rank;              /**< Rank in its group, by link */
    bool group_relation;       /**< One of its relations is to a kind of its group, by link */
    bool broken;               /**< In a cycle with a max or too deep, by link: places nothing */
    uint64_t places;           /**< Kinds of the instances it places itself, by link */
    PcgFit fit;                /**< How a place fits a rectangle */
    bool layout;               /**< It emits terrain modifiers or areas, or its rules lead to one */
    double band[2];            /**< Meters inside the edge a band starts and ends, 0 end for none */
    double inset[4];           /**< Meters an inset moves in every edge, the front, the back and
                                *   the sides beyond that */
    ecs_entity_t roads[BOX_PCG_ROADS]; /**< Roads of lots, unused 0 */
    int32_t road_count;        /**< Roads of lots */
    PcgRange lot_width;         /**< Width of lots */
    PcgRange lot_depth;         /**< Depth of lots */
    float setback;             /**< Meters from a road to its lots */
    float gap;                 /**< Meters between two lots */
    PcgAxis axis;              /**< Axis of a split; its parts emit the options */
    float sizes[BOX_PCG_PARTS]; /**< Meters of each part of a split, 0 for a flexible one */
    float flexes[BOX_PCG_PARTS]; /**< Share of each flexible part of a split */
    PcgAlongMode along_mode;   /**< How items of an along go along an edge */
    float lengths[BOX_PCG_ITEMS]; /**< Length of each item of an along */
    ecs_entity_t joint;        /**< Prefab of an along at the corners, 0 for none */
    uint64_t joint_kinds;      /**< Kinds of the joint, by link */
    float along_spacing;       /**< Meters between the items of an along */
    float along_inset;         /**< Meters inside the edge the instances of an along stand */
    bool along_inside;         /**< The instances of an along face into the region */
    bool open_front;           /**< An along leaves the front of a rectangle open */
    PcgStamp stamp;            /**< The area a stamp emits */
    PcgGrade grade;            /**< The modifier a grade emits */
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
    bool variants;              /**< Whether any production selects variants */
    ecs_vec_t prods;           /**< box_pcg_prod_t */
    ecs_vec_t rules;           /**< box_pcg_rule_t, the first the root, -1 entity for none */
    ecs_vec_t starts;          /**< int32_t, the rules started on the region */
    uint64_t hash;             /**< Hash of the program */
    double margin;             /**< Meters beyond a chunk its derivations reach from */
    bool materials;            /**< Reads the materials of the ground */
    bool invalid;              /**< A rule or production could not be compiled */
    int32_t relation_count;    /**< Relations of all its productions */
    bool layout;               /**< A production emits terrain modifiers or areas */
} box_pcg_program_t;

/** An instance a derivation placed */
typedef struct box_pcg_placement_t {
    ecs_entity_t variant_set;   /**< Set of eligible variants */
    ecs_entity_t production;    /**< Production that emitted this placement */
    PcgSection start, end;      /**< Endpoints of the placed span */
    int32_t choice_seed;        /**< Seed for selecting a variant */
    int32_t index;              /**< Index within the production */
    float width, depth;         /**< Footprint dimensions */
    uint64_t id;               /**< Id of the instance */
    ecs_entity_t prefab;       /**< Its prefab */
    int32_t item;              /**< Index of the item of the production that placed it */
    char name[32];             /**< Name of its slot, empty for one named after its id */
    Position p;                /**< Position, absolute or in the space of the owner */
    Rotation r;                /**< Rotation */
    Scale s;                   /**< Scale */
    uint64_t kinds;            /**< Kinds of the instance */
    const ecs_entity_t *tags;  /**< BOX_PCG_PLACE_KINDS kind tags added to it, NULL for none */
    uint64_t origin;           /**< Id of the candidate of the group it derives from, 0 for none */
    int32_t rank;              /**< Rank in its group of the production of the origin */
    int32_t stratum;           /**< Stratum of the production that placed it */
    int32_t group;             /**< Group of the production that placed it, -1 for none */
    int32_t gate;              /**< Gate of a layout that keeps or hides it, -1 for none */
    float align;               /**< Tilt toward the normal of the ground, 0 upright, 1 along it */
    uint32_t ground;           /**< BOX_PCG_GROUND_* flags of a station of a path */
    float half;                /**< Half the length of a station of a path along heading */
    float heading;             /**< Angle of the direction of a station of a path, atan2 of Z
                                *   and X */
    int32_t cond;              /**< Production whose condition the GPU tests on it plus one, 0 for
                                *   none */
    float random;              /**< Random value the condition compares its weight with */
} box_pcg_placement_t;

/** The gate of a layout: the slope and height of the authored ground at a point, which the GPU
 * tests, keep or hide what the layout emits under the element there */
typedef struct box_pcg_gate_t {
    uint64_t id;               /**< Id of the gate */
    double x;                  /**< Absolute X of the point */
    double z;                  /**< Absolute Z of the point */
    PcgRange height;           /**< Heights it keeps, unset for any */
    PcgRange slope;            /**< Slopes it keeps in degrees, unset for any */
    float factor;              /**< Weight of the rest of the condition */
    float random;              /**< Random value of the element, kept below the weight */
} box_pcg_gate_t;

/** A scatter of the layout on one of its regions, which the GPU runs */
typedef struct box_pcg_scatter_t {
    uint64_t id;               /**< Id of the region element */
    int32_t prod;              /**< Index of the scatter production */
    uint32_t seed;             /**< Seed of its lattice */
    box_pcg_region_t region;   /**< The region, absolute */
    int32_t gate;              /**< Gate of a layout that keeps or hides it, -1 for none */
    ecs_entity_t anchor;       /**< TerrainAnchor entity of its gate, 0 for none */
} box_pcg_scatter_t;

/** A terrain modifier or area the layout emits */
typedef struct box_pcg_emitted_t {
    uint64_t id;               /**< Id of the element it is emitted for */
    const box_pcg_prod_t *prod; /**< The grade or stamp */
    int32_t shape;             /**< 0 a rectangle, 1 an ellipse, 2 the shape of the region */
    double x;                  /**< Absolute X of its middle */
    double z;                  /**< Absolute Z of its middle */
    double yaw;                /**< Turn about Y of a rectangle in radians */
    double size[2];            /**< Size of a rectangle along its X and Z, or radii */
    int32_t gate;              /**< Gate that keeps or hides it, -1 for none */
} box_pcg_emitted_t;

/** What an evaluation counted */
typedef struct box_pcg_stats_t {
    int32_t candidates;        /**< Candidates of scatters in the chunk */
    int32_t thinned;           /**< Removed by the density or the spacing */
    int32_t filtered;          /**< Removed by a condition or an unknown ground */
    int32_t avoided;           /**< Removed by the avoid of a front end */
} box_pcg_stats_t;

struct box_pcg_world_t;
struct box_pcg_gather_t;

/** An evaluation of a program over a chunk */
typedef struct box_pcg_eval_t {
    struct pcg_model_cache_t *model; /**< Cached model queries for this evaluation */
    ecs_entity_t area;          /**< Area currently being evaluated */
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
    struct box_pcg_world_t *pw; /**< The relations of the areas, NULL to ignore relations */
    int32_t limit;             /**< Productions of this stratum and higher are skipped */
    int32_t group;             /**< Group whose relations to itself are skipped, -1 for none */
    bool failed;               /**< A lower stratum it reads waits for the ground */
    struct box_pcg_gather_t *gathered; /**< Objects of each relation, gathered on first use */
    int32_t stage;             /**< BOX_PCG_DRESSING, BOX_PCG_LAYOUT or BOX_PCG_REGIONS */
    ecs_vec_t *gates;          /**< box_pcg_gate_t of a layout, NULL to keep what gates test */
    int32_t gate;              /**< Gate of the element being run, -1 for none */
    ecs_vec_t *emits;          /**< box_pcg_emitted_t of a layout, NULL to emit nothing */
    ecs_vec_t *scatters;       /**< box_pcg_scatter_t of the scatters the layout reaches on its
                                *   regions, NULL to skip them */
    ecs_entity_t shape_entity; /**< Entity whose shape is the region of the evaluation */
} box_pcg_eval_t;

/** A chunk of an area: a cell of its grid or a tile over its shape */
typedef struct box_pcg_chunk_t {
    int64_t key;               /**< Key of the chunk in the area */
    double rect[4];            /**< Absolute x0, z0, x1, z1 */
    bool dirty;                /**< Waits for an evaluation */
    bool queued;               /**< In the queue of the area */
    uint64_t seen;             /**< Refresh of the tiles that last found it */
    ecs_vec_t entities;        /**< ecs_entity_t of its instances */
} box_pcg_chunk_t;

/** An object a production placed, as the relations of higher strata read it */
typedef struct box_pcg_object_t {
    double x;                  /**< Absolute X */
    double z;                  /**< Absolute Z */
    uint64_t kinds;            /**< Its kinds */
    uint64_t origin;           /**< Id of the candidate of the group it derives from, 0 for none */
    int32_t rank;              /**< Rank in its group of the production of the origin */
    int32_t stratum;           /**< Stratum of the production that placed it */
    int32_t group;             /**< Group of the production that placed it, -1 for none */
} box_pcg_object_t;

/** The runtime of a pcg.Area */
typedef struct box_pcg_area_t {
    int32_t producer;           /**< Index of the producer of this area */
    uint64_t generation;        /**< Generation counter for its tiles */
    ecs_entity_t entity;       /**< The area entity */
    struct box_pcg_world_t *pw; /**< Shared state of the procedural world */
    ecs_map_t chunks;          /**< Key to box_pcg_chunk_t* */
    ecs_map_t promoted;        /**< Ids of records made entities by box_pcg_promote */
    ecs_map_t displaced;        /**< Instances displaced during reconciliation */
    ecs_map_t owners;          /**< Instance entity to the key of the chunk that holds it */
    ecs_vec_t queue;           /**< int64_t keys of the chunks waiting for an evaluation */
    box_pcg_program_t program; /**< The rules it runs */
    bool compiled;             /**< Whether program holds a compilation */
    uint64_t revision;         /**< Revision of the rules program was compiled at */
    ecs_entity_t rule;         /**< Rule program was compiled from */
    bool materials;            /**< Whether program was compiled with the material rules */
    uint64_t inputs;           /**< Hash of what every chunk depends on */
    uint64_t seen;             /**< Refresh of the tiles */
    bool scanned;              /**< Whether the loaded cells of its grid were added */
    ecs_vec_t exclusions;       /**< Shapes that exclude placements */
    box_pcg_shape_t shape;     /**< Its region */
    uint64_t shape_hash;       /**< Hash of what the shape was measured from */
    ecs_entity_t ground;       /**< Its ground terrain */
    uint64_t height_hash;      /**< Terrain heights used to evaluate its CPU chunks */
    double anchor[3];          /**< World position of the entity */
    int32_t seed;              /**< Seed of its derivations */
    double size[2];            /**< Edge of its chunks along X and Z */
    double bounds[4];          /**< Absolute rectangle its chunks cover */
    int32_t instances;         /**< Instances of all chunks */
    int32_t evaluations;       /**< Chunk evaluations */
    int32_t cached;            /**< Chunks of another area evaluated for its relations this
                                *   frame */
    uint64_t places;           /**< Kinds its productions place, by link */
    uint64_t relates;          /**< Kinds its relations measure, by link */
    double reach;              /**< Greatest distance its relations measure, by link */
    uint64_t link;             /**< Hash of what the link gave its program */
    int32_t strata;            /**< Highest stratum of its productions, by link */
    bool cyclic;               /**< A production is in a cycle with a max, by link */
    ecs_entity_t shape_entity; /**< Entity whose shape is its region, 0 for none */
    uint64_t roads;            /**< Hash of the roads of its lots */
    bool laid;                 /**< Its layout was evaluated for layout_key */
    uint64_t layout_key;       /**< Hash of what its layout was evaluated from */
    uint64_t laid_frame;       /**< Frame what its layout emitted last changed in */
    bool layout_invalid;       /**< Its layout cannot emit: no shape, or not below its terrain */
    ecs_vec_t emitted;         /**< box_pcg_emitted_ent_t of what its layout emitted */
    int32_t modifiers;         /**< Terrain modifiers its layout emitted */
    int32_t areas;             /**< Terrain areas its layout emitted */
    struct box_pcg_gpu_area_t *place; /**< Its placement on the GPU (place.c), NULL on the CPU */
    ecs_vec_t fixed;           /**< box_pcg_fixed_t, the instances of the regions of an area
                                *   placed on the GPU */
    int32_t fixed_revision;    /**< Raised when fixed or scatters change */
    ecs_vec_t scatters;        /**< box_pcg_scatter_t of the regions of an area placed on the
                                *   GPU */
    ecs_vec_t stations;        /**< box_pcg_fixed_t set by box_pcg_area_stations, grounded with
                                *   the fixed points */
    int32_t stations_revision; /**< Raised when stations changes */
    int32_t visible;           /**< Records placed on the GPU drawn without entities */
    int32_t declared;          /**< Raised when a script declares a child of the area, 0 while
                                *   none has */
} box_pcg_area_t;

/** A fixed point stands level at the highest ground under its length */
#define BOX_PCG_GROUND_STEPPED (1u)

/** A fixed point rolls about its Z with the ground at the ends of its length */
#define BOX_PCG_GROUND_ROLL (2u)

/** The roll of a fixed point turns the other way, as its +Z faces left of its length */
#define BOX_PCG_GROUND_FLIP (4u)

/** A fixed point is a skirt under a stepped one: its scale Y is the depth from its top to the
 * lowest ground under its length plus its sink, and it is dropped when that is not deeper than
 * a centimeter */
#define BOX_PCG_GROUND_SKIRT (8u)

/** An instance of a region of an area placed on the GPU: placed by the layout, its height and
 * whether its gate keeps it found by the GPU */
typedef struct box_pcg_fixed_t {
    uint64_t id;               /**< Id of the instance */
    ecs_entity_t prefab;       /**< Its prefab */
    uint64_t kinds;            /**< Kinds of the instance */
    ecs_entity_t tags[BOX_PCG_PLACE_KINDS]; /**< Kind tags added to it, unused 0 */
    Position p;                /**< Absolute X and Z, and Y above the ground */
    Rotation r;                /**< Rotation */
    Scale s;                   /**< Scale */
    float align;               /**< Tilt toward the normal of the ground the GPU finds, 0 upright,
                                *   1 along it */
    ecs_entity_t anchor;       /**< TerrainAnchor entity of its gate, 0 for none */
    uint32_t ground;           /**< BOX_PCG_GROUND_* flags of how the GPU grounds it */
    float half;                /**< Half its length along heading, for stepped and roll */
    float heading;             /**< Absolute angle of the direction of its length in the XZ
                                *   plane, atan2 of Z and X */
    int32_t cond;              /**< Node whose condition the GPU tests on it plus one, 0 for
                                *   none */
    float random;              /**< Random value the condition compares its weight with */
} box_pcg_fixed_t;

/** An entity a layout emitted */
typedef struct box_pcg_emitted_ent_t {
    uint64_t id;               /**< Id of its element */
    ecs_entity_t entity;       /**< The TerrainModifier or TerrainArea entity */
    bool area;                 /**< A TerrainArea */
    bool anchor;               /**< A TerrainAnchor, else a TerrainModifier */
    uint64_t hash;             /**< Hash of what was set on it */
} box_pcg_emitted_ent_t;

/** A kind the relations measure: a tag carried by objects, or the shapes of areas */
typedef struct box_pcg_kind_t {
    bool model;                 /**< Whether to include model entities */
    ecs_vec_t instances;        /**< Instances of the kind used for distance queries */
    ecs_entity_t entity;       /**< The kind entity */
    bool tag;                  /**< A pcg.Kind tag, else a TerrainArea or a Biome */
    float radius;              /**< Meters of the disc of an object */
    double reach;              /**< Greatest distance a relation measures, radius included */
    ecs_vec_t shapes;          /**< box_pcg_shape_t of the areas of an area kind */
    uint64_t shape_hash;       /**< Hash of what the shapes were measured from */
    double bounds[4];          /**< Bounds of the shapes */
    bool measured;             /**< Whether the shapes were measured since the link */
} box_pcg_kind_t;

/** Release the spatial cache of a placement kind.
 *
 * @param kind Kind and its cached instances
 */
void box_pcg_kind_clear(
    box_pcg_kind_t *kind);

/** Refresh the cached shapes and bounds of a kind.
 *
 * @param w The world
 * @param pw Shared procedural world state
 * @param index Index of the element
 */
void box_pcg_kind_refresh(
    const ecs_world_t *w,
    struct box_pcg_world_t *pw,
    int32_t index);

/** Measure distance to a kind within a search limit.
 *
 * @param w The world
 * @param kind Kind and its cached instances
 * @param skip Entity to exclude
 * @param x Horizontal X coordinate
 * @param z Horizontal Z coordinate
 * @param limit Maximum search distance
 * @return Nearest distance
 */
float box_pcg_kind_distance(
    const ecs_world_t *w,
    const box_pcg_kind_t *kind,
    ecs_entity_t skip,
    float x,
    float z,
    float limit);

/** Evaluate the model conditions of a placement.
 *
 * @param ev Current evaluation
 * @param when Placement condition
 * @param x Horizontal X coordinate
 * @param z Horizontal Z coordinate
 * @return Whether the placement is allowed
 */
bool box_pcg_when_model(
    box_pcg_eval_t *ev,
    const box_pcg_when_t *when,
    float x,
    float z);

/** Generate placements over the active station ranges of a path.
 *
 * @param ev Current evaluation
 * @param prod Active production
 * @param elem Element being evaluated
 * @return Whether the path was handled
 */
bool box_pcg_path_items(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem);

/** Apply the template value of a placement to its child.
 *
 * @param world The world
 * @param child Entity receiving the value
 * @param pl Placement record
 */
void box_pcg_place_value(
    ecs_world_t *world,
    ecs_entity_t child,
    const box_pcg_placement_t *pl);

/** An object placed by hand, as the index of the kinds holds it */
typedef struct box_pcg_hand_t {
    double x;                  /**< Absolute X */
    double z;                  /**< Absolute Z */
    uint64_t kinds;            /**< Its kinds */
    int64_t bucket;            /**< Key of its bucket */
} box_pcg_hand_t;

/** Dependencies and extent of one procedural producer */
typedef struct box_pcg_producer_t {
    ecs_entity_t entity;        /**< Producer entity */
    uint64_t inputs;            /**< Hash of producer inputs */
    uint64_t kinds;             /**< Kinds affected by this producer */
    double bounds[4];           /**< Horizontal bounds of the producer */
} box_pcg_producer_t;

/** The relations of all pcg.Area entities: their kinds, the strata of their productions and
 * the index of the objects placed by hand */
typedef struct box_pcg_world_t {
    ecs_vec_t producers;        /**< Producers of the last completed pass */
    ecs_vec_t next_producers;   /**< Producers being collected */
    ecs_map_t changed_rules;    /**< Rules changed since compilation */
    uint64_t compiled_revision; /**< Revision of the compiled rules */
    ecs_world_t *world;        /**< The world, set by the system */
    uint64_t revision;         /**< Raised by a change of any rule, production, material or kind */
    uint64_t linked;           /**< Hash of what the link was made from */
    uint64_t frame;            /**< Frames evaluated */
    ecs_vec_t areas;           /**< box_pcg_area_t* of this frame */
    box_pcg_kind_t kinds[BOX_PCG_KINDS]; /**< The kinds, by link */
    int32_t kind_count;        /**< Kinds used */
    bool active;               /**< Some production has a relation */
    bool shapes;               /**< Some kind is an area kind */
    ecs_map_t observers;       /**< Kind tag to the observer of its objects */
    ecs_map_t hand;            /**< Entity to box_pcg_hand_t* */
    ecs_map_t buckets;         /**< Key of a bucket to ecs_vec_t* of the entities in it */
    ecs_map_t pending;         /**< Entities whose kinds or place may have changed */
    ecs_map_t emitted;         /**< Terrain to the hash of the modifiers the layouts emitted on
                                *   it */
    ecs_map_t copies;          /**< Key of a prefab in a scene to the root of its copy, whose
                                *   templates ran (look.c) */
    ecs_map_t copy_hashes;     /**< Key of a prefab in a scene to the hash of the prefab its copy
                                *   was made from */
    struct box_pcg_queue_t *queue; /**< Batches of placement on the GPU (place.c), NULL before
                               *   an area places on the GPU */
    bool unavailable;          /**< It warned that areas on a terrain cannot place without a GPU
                                *   backend */
    box_terrain_watch_t inputs; /**< Watch on inputs to the model */
    bool refresh, settled;      /**< Refresh request and completion state */
    box_terrain_watch_t looks; /**< The prefabs the looks of the areas walked, raised by any
                                *   change of one of them */
    uint64_t looks_epoch;      /**< Raised with looks: every area finds its looks again */
    box_terrain_watch_t anchors; /**< The gates of the scatters the tiles read */
    box_terrain_watch_t link;  /**< The prefabs and kinds the link reads */
    uint64_t link_areas;       /**< Hash of the areas and programs the link was checked for */
    uint64_t epoch;            /**< Raised by a change of anything the jobs of the tiles read: a
                                *   tile, its records, a program, the ground or a gate */
    uint64_t placed;           /**< Hash of the areas of the last frame */
    bool watching;             /**< The watches are started */
} box_pcg_world_t;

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

/** Prepare the ground of an evaluation on the CPU.
 *
 * @param plane Absolute Y of the plane
 * @param out Receives the ground
 */
void box_pcg_ground_init(
    double plane,
    box_pcg_ground_t *out);

/** Get the ground under a point.
 *
 * @param g The ground
 * @param x Absolute X
 * @param z Absolute Z
 * @param out Receives the sample
 */
void box_pcg_sample(
    const box_pcg_ground_t *g,
    double x,
    double z,
    box_pcg_sample_t *out);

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
    const box_pcg_weight_t *items,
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

/** Check the inputs of a compiled program against changed entities.
 *
 * @param p Compiled generation rules
 * @param changed Changed inputs
 * @return Whether recompilation is needed
 */
bool box_pcg_program_changed(
    const box_pcg_program_t *p,
    const ecs_map_t *changed);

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

/** Find the absolute X and Z, height offset, flags, half lengths and headings the GPU uses to
 * ground PathPlace stations. Every stepped item has a skirt station that the GPU drops where there
 * is no depth.
 *
 * @param world The world
 * @param e The PathPlace entity
 * @param config The PathPlace, on a ground with a ground_mode
 * @param out Receives box_pcg_placement_t
 * @param status Receives the counts
 * @return Whether the path is valid
 */
bool box_pcg_along_stations(
    ecs_world_t *world,
    ecs_entity_t e,
    const PathPlace *config,
    ecs_vec_t *out,
    PathPlaceStatus *status);

/** Evaluate the instances of a PathPlace along its path, on the meshes below it with a
 * ground_mode.
 *
 * @param world The world
 * @param e The PathPlace entity
 * @param config The PathPlace
 * @param out Receives box_pcg_placement_t named after their slots, in the space of e
 * @param status Receives the counts
 */
void box_path_place_along(
    ecs_world_t *world,
    ecs_entity_t e,
    const PathPlace *config,
    ecs_vec_t *out,
    PathPlaceStatus *status);

/** Make a region of an oriented rectangle.
 *
 * @param out Receives the region
 * @param c Absolute X and Z of its middle
 * @param u Unit axis along its front edge
 * @param v Unit axis from its front edge to its back
 * @param hu Half its size along u
 * @param hv Half its size along v
 */
void box_pcg_region_rect(
    box_pcg_region_t *out,
    const double c[2],
    const double u[2],
    const double v[2],
    double hu,
    double hv);

/** Get the signed distance to a region, negative inside.
 *
 * @param ev The evaluation
 * @param r The region, NULL for that of the evaluation
 * @param x Absolute X
 * @param z Absolute Z
 * @return The distance in meters, a large negative value for a region without a shape
 */
double box_pcg_region_distance(
    const box_pcg_eval_t *ev,
    const box_pcg_region_t *r,
    double x,
    double z);

/** Get the bounds of a region.
 *
 * @param ev The evaluation
 * @param r The region, NULL for that of the evaluation
 * @param out Receives the absolute least x and z and greatest x and z
 */
void box_pcg_region_bounds(
    const box_pcg_eval_t *ev,
    const box_pcg_region_t *r,
    double out[4]);

/** Get the region of an element, a band of the region of the evaluation for none.
 *
 * @param ev The evaluation
 * @param r The region of the element, NULL for that of the evaluation
 * @param out Receives the region
 */
void box_pcg_region_get(
    const box_pcg_eval_t *ev,
    const box_pcg_region_t *r,
    box_pcg_region_t *out);

/** Get the rectangle of a region: a rectangle less the meters inside its edge it starts at, or
 * the Rectangle shape of the evaluation, whose front faces -Z of the shape.
 *
 * @param ev The evaluation
 * @param r The region, NULL for that of the evaluation
 * @param out Receives the rectangle
 * @return Whether the region is a rectangle that is not empty
 */
bool box_pcg_region_as_rect(
    const box_pcg_eval_t *ev,
    const box_pcg_region_t *r,
    box_pcg_region_t *out);

/** Run a pcg.Band on a region (region.c).
 *
 * @param ev The evaluation
 * @param prod The band
 * @param elem The region
 */
void box_pcg_band(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem);

/** Run a pcg.Inset on a region (region.c).
 *
 * @param ev The evaluation
 * @param prod The inset
 * @param elem The region
 */
void box_pcg_inset(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem);

/** Run a pcg.Split on a rectangle (region.c).
 *
 * @param ev The evaluation
 * @param prod The split
 * @param elem The rectangle
 */
void box_pcg_split(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem);

/** Run a pcg.Lots on a region: the lots of the whole region in order, whatever the chunk, so
 * every chunk keeps the same (region.c).
 *
 * @param ev The evaluation
 * @param prod The lots
 * @param elem The region
 */
void box_pcg_lots(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem);

/** Run a pcg.Along on the edges of a region (region.c).
 *
 * @param ev The evaluation
 * @param prod The along
 * @param elem The region
 */
void box_pcg_edges(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem);

/** Record the terrain modifier of a pcg.Grade or the area of a pcg.Stamp on an element, in the
 * emits of a layout (region.c).
 *
 * @param ev The evaluation
 * @param prod The grade or stamp
 * @param elem The element
 */
void box_pcg_emit_terrain(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem);

/** Hand a region a production derived to what it emits, when the region reaches the rectangle
 * of the evaluation and the condition of the production keeps the middle of a rectangle.
 *
 * @param ev The evaluation
 * @param prod The production
 * @param emit What it emits
 * @param elem The region
 */
void box_pcg_hand(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_emit_t *emit,
    const box_pcg_elem_t *elem);

/** Check whether the GPU tests the condition of a production of the regions of a layout on
 * each instance it puts, as it reads what the layout cannot: relations, materials or a field.
 *
 * @param prod The production
 * @return Whether it does
 */
bool box_pcg_when_deferred(
    const box_pcg_prod_t *prod);

/** Read the ground a production reads at a point and decide whether its condition keeps it.
 *
 * @param ev The evaluation
 * @param prod The production
 * @param elem The point
 * @param g Receives the ground
 * @return Whether it is kept
 */
bool box_pcg_keep_at(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    box_pcg_elem_t *elem,
    box_pcg_sample_t *g);

/** Place a prefab upright at a point on the final ground with a yaw and a scale along X, when
 * the point is in the chunk and the condition of the production keeps it.
 *
 * @param ev The evaluation
 * @param prod The production
 * @param elem The point, its id that of the instance
 * @param prefab The prefab
 * @param item Index of the item of the production, -1 for none
 * @param kinds Kinds of the instance
 * @param yaw Yaw in radians
 * @param stretch Scale along X
 */
void box_pcg_put(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    box_pcg_elem_t *elem,
    ecs_entity_t prefab,
    int32_t item,
    uint64_t kinds,
    float yaw,
    float stretch);

/** Reevaluate the whole layout without sampling ground when its inputs change. Match modifiers,
 * areas and anchors to named children by id. Retain region instances for the GPU to ground when the
 * area uses GPU placement (layout.c).
 *
 * @param world The world
 * @param pw The relations
 * @param e The area entity
 * @param a The area runtime, its inputs up to date
 * @param gpu Whether the area places on the GPU, which grounds the instances of its regions
 * @param changed Receives whether it was evaluated again, so the chunks read it again
 * @return Whether it is evaluated
 */
bool box_pcg_layout_update(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    ecs_entity_t e,
    box_pcg_area_t *a,
    bool gpu,
    bool *changed);

/** Check whether the chunks of an area over a rectangle may read the ground: its layout is
 * evaluated, and what it emitted resolved (layout.c).
 *
 * @param world The world
 * @param pw The relations
 * @param a The area runtime
 * @return Whether they may
 */
bool box_pcg_layout_ready(
    const ecs_world_t *world,
    const box_pcg_world_t *pw,
    const box_pcg_area_t *a);

/** Add a gate to the gates of an evaluation and make it the gate of the element being run.
 *
 * @param ev The evaluation, with gates
 * @param id Id of the gate
 * @param x Absolute X of its point
 * @param z Absolute Z of its point
 * @param when The condition whose slope and height it tests, NULL for none
 * @param factor Weight of the rest of the condition
 * @param random Random value of the element
 */
void box_pcg_gate_add(
    box_pcg_eval_t *ev,
    uint64_t id,
    double x,
    double z,
    const box_pcg_when_t *when,
    float factor,
    float random);

/** Put the modifiers the layouts of the areas emitted on top of the stacks of their terrains, in
 * the order of their ids, when they changed (layout.c).
 *
 * @param world The world
 * @param pw The relations, with the areas of this frame
 */
void box_pcg_layout_register(
    ecs_world_t *world,
    box_pcg_world_t *pw);

/** Free what the layout of an area holds, releasing what it emitted unless the entities go with
 * the area (layout.c).
 *
 * @param world The world, NULL while the area entity is deleted
 * @param a The area runtime
 */
void box_pcg_layout_free(
    ecs_world_t *world,
    box_pcg_area_t *a);

/** Free what an evaluation gathered.
 *
 * @param ev The evaluation
 */
void box_pcg_model_cache_fini(
    box_pcg_eval_t *ev);

/** Sample water through the evaluation cache.
 *
 * @param ev Current evaluation
 * @param position World position to sample
 * @param level Receives the water level when requested
 * @return Water depth
 */
float box_pcg_eval_water(
    box_pcg_eval_t *ev,
    vec3 position,
    double *level);

/** Release the transient data of a placement evaluation.
 *
 * @param ev Current evaluation
 */
void box_pcg_eval_fini(
    box_pcg_eval_t *ev);

/** Initialize the relations of the areas.
 *
 * @param pw The relations
 */
void box_pcg_world_init(
    box_pcg_world_t *pw);

/** Clear the world index of active areas.
 *
 * @param pw Shared procedural world state
 */
void box_pcg_world_areas_clear(
    box_pcg_world_t *pw);

/** Register an area with the world index.
 *
 * @param pw Shared procedural world state
 * @param a Placement area
 */
void box_pcg_world_area_add(
    box_pcg_world_t *pw,
    box_pcg_area_t *a);

/** Detach an area from the world index.
 *
 * @param a Placement area
 */
void box_pcg_world_area_remove(
    box_pcg_area_t *a);

/** Free the relations of the areas, deleting the observers of the kinds when world is alive.
 *
 * @param world The world, NULL while it is deleted
 * @param pw The relations
 */
void box_pcg_world_fini(
    ecs_world_t *world,
    box_pcg_world_t *pw);

/** Watch the entities the link of the areas reads: the prefabs their productions place and the
 * kinds of their relations, after the watch of the link was cleared.
 *
 * @param world The world
 * @param pw The relations, its areas compiled
 */
void box_pcg_link_watch(
    const ecs_world_t *world,
    box_pcg_world_t *pw);

/** Hash what the link of the areas is made from: their programs, the kinds and the kinds of
 * the prefabs they place.
 *
 * @param world The world
 * @param pw The relations, its areas compiled
 * @return The hash
 */
uint64_t box_pcg_link_inputs(
    const ecs_world_t *world,
    const box_pcg_world_t *pw);

/** Link the programs of the areas: resolve the kinds of their relations and of what they place,
 * order their productions in strata, group the cycles of min relations and fail those with a
 * max, then rebuild the index of the objects placed by hand.
 *
 * @param world The world
 * @param pw The relations, its areas compiled
 */
void box_pcg_link(
    ecs_world_t *world,
    box_pcg_world_t *pw);

/** Bring the index of the objects placed by hand up to date with the entities that changed and
 * invalidate what reads them.
 *
 * @param world The world
 * @param pw The relations
 */
void box_pcg_hand_update(
    ecs_world_t *world,
    box_pcg_world_t *pw);

/** Find the objects placed by hand with some of a set of kinds whose bucket of the index
 * overlaps a rectangle, bucket by bucket.
 *
 * @param pw The relations
 * @param kinds The kinds
 * @param r The rectangle, min x, min z, max x, max z
 * @param out Receives const box_pcg_hand_t*, appended
 */
void box_pcg_hand_find(
    const box_pcg_world_t *pw,
    uint64_t kinds,
    const double r[4],
    ecs_vec_t *out);

/** Measure the shapes of the area kinds again when they changed and invalidate what reads
 * them.
 *
 * @param world The world
 * @param pw The relations
 */
void box_pcg_kinds_refresh(
    const ecs_world_t *world,
    box_pcg_world_t *pw);

/** Invalidate what reads objects of kinds within a rectangle: the chunks of the areas whose
 * relations measure them, and in turn what reads what those place.
 *
 * @param pw The relations
 * @param kinds The kinds
 * @param rect Absolute x0, z0, x1, z1 of the objects that changed
 */
void box_pcg_changed(
    box_pcg_world_t *pw,
    uint64_t kinds,
    const double rect[4]);

/** Get the weight of the relations of a production at a point.
 *
 * @param ev The evaluation
 * @param prod The production
 * @param elem The point
 * @return The weight, negative while a lower stratum waits for the ground
 */
float box_pcg_relations_weight(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem);

/** Get the objects an area places over a rectangle up to a stratum: the records of an area on
 * the GPU, else its chunks on the plane evaluated without instances, none for an area on a
 * terrain that does not place on the GPU.
 *
 * @param pw The relations
 * @param a The area
 * @param rect Absolute x0, z0, x1, z1
 * @param limit Productions of this stratum and higher are skipped
 * @param group Group whose relations to itself are skipped, -1 for none
 * @param out Receives box_pcg_object_t, appended
 * @return Whether they are known, false while a relation of a chunk waits
 */
bool box_pcg_area_objects(
    box_pcg_world_t *pw,
    box_pcg_area_t *a,
    const double rect[4],
    int32_t limit,
    int32_t group,
    ecs_vec_t *out);

/** Invalidate the chunks of an area that touch a rectangle.
 *
 * @param a The area
 * @param rect Absolute x0, z0, x1, z1
 */
void box_pcg_area_touch(
    box_pcg_area_t *a,
    const double rect[4]);

/** Place the instances of an area on the GPU (place.c): compile its placement program, run the
 * jobs of the tiles around the foci and make the records of the GPU its instances.
 *
 * @param world The world
 * @param pw The relations
 * @param config The area
 * @param a The area runtime
 * @param status Receives what the jobs did
 * @return Whether it places on the GPU, false without a GPU backend or when the GPU cannot run
 * its rules
 */
bool box_pcg_place_update(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    const PcgArea *config,
    box_pcg_area_t *a,
    PcgStatus *status);

/** Run the batches of the areas that place on the GPU: apply the results read back, then queue
 * the jobs the areas scheduled this frame.
 *
 * @param world The world
 * @param pw The relations
 */
void box_pcg_place_frame(
    ecs_world_t *world,
    box_pcg_world_t *pw);

/** Get the objects an area that places on the GPU placed within a rectangle, from its records.
 *
 * @param a The area runtime
 * @param rect Absolute rectangle
 * @param limit Strata of the objects, below it
 * @param out Receives box_pcg_object_t, appended
 */
void box_pcg_place_objects(
    const box_pcg_area_t *a,
    const double rect[4],
    int32_t limit,
    ecs_vec_t *out);

/** Check whether an area places on the GPU.
 *
 * @param a The area runtime
 * @return Whether it does
 */
bool box_pcg_place_active(
    const box_pcg_area_t *a);

/** Check whether a GPU backend runs the batches of placement of a world, so that areas and
 * scatters on a terrain or the plane place on the GPU.
 *
 * @param world The world
 * @return Whether one does
 */
bool box_pcg_place_gpu(
    const ecs_world_t *world);

/** Check whether the GPU cannot run the rules of an area, once it compiled them.
 *
 * @param a The area runtime
 * @return Whether it cannot
 */
bool box_pcg_place_unsupported(
    const box_pcg_area_t *a);

/** Free the placement on the GPU of an area, releasing its instances when world is alive.
 *
 * @param world The world, NULL when it is deleted
 * @param a The area runtime
 */
void box_pcg_place_free(
    ecs_world_t *world,
    box_pcg_area_t *a);

/** Free the batches of placement on the GPU of the relations.
 *
 * @param pw The relations
 */
void box_pcg_place_world_fini(
    box_pcg_world_t *pw);

/** Register the components of box.world.pcg and the system that evaluates pcg.Area.
 *
 * @param world The world, in the scope of box.world
 */
void box_world_pcg_import(
    ecs_world_t *world);

#endif
