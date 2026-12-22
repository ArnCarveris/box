/**
 * @file box/pcg.h
 * @brief Procedural placement grammar of box.world.pcg: rules whose productions turn a region
 * into points and points into instances of prefabs, placed on the GPU, or on the plane evaluated
 * in chunks on the CPU.
 *
 * Every element of a derivation has an id, the hash of the id of its parent, the index of the
 * production and its own index, or for a scattered point the hash of its world anchored cell.
 * Random values are hashes of an id, so a chunk is the same whatever else is loaded.
 */

#ifndef BOX_PCG_H
#define BOX_PCG_H

#include "types.h"
#include "world.h"
#include "terrain.h"
#include "transform.h"

#ifdef BOX_WORLD_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif



/** Prefabs a pcg.Place picks from at most */
#define BOX_PCG_ITEMS (16)

/** Options a pcg.Choice picks from at most */
#define BOX_PCG_OPTIONS (8)

/** Materials a pcg.When sums the weights of at most */
#define BOX_PCG_MATERIALS (8)

/** Relations a pcg.When holds at most */
#define BOX_PCG_RELATIONS (8)

/** Kinds a pcg.Place adds to its instances at most */
#define BOX_PCG_PLACE_KINDS (4)

/** Parts a pcg.Split divides a rectangle into at most */
#define BOX_PCG_PARTS (8)

/** Items of different lengths a pcg.Along fits at most */
#define BOX_PCG_ALONG_ITEMS (8)

/** A range of a value: a weight of 1 from min to max, fading to 0 over fade beyond each end, a
 * step without fade. A max below min leaves the top open, so {min: 6} is at least 6. All zero
 * for no range. */
ECS_STRUCT(PcgRange, {
    float min;           /**< Lowest value of full weight */
    float max;           /**< Highest value of full weight, below min for no limit */
    float fade;          /**< Distance beyond each end over which the weight fades to 0 */
});

/** A count drawn at random from min to max, both included. In script {5, 11}. */
ECS_STRUCT(PcgCount, {
    int32_t min;         /**< Least count */
    int32_t max;         /**< Greatest count, below min for min */
});

/** Footprint and ground information passed to a region template */
ECS_STRUCT(PcgRegion, {
    ecs_vec(PlanPoint) footprint; /**< Boundary points in the local XZ plane */
    bool round;                   /**< Whether the footprint is round */
    float width;                  /**< Width along X */
    float depth;                  /**< Depth along Z */
    float grade;                  /**< Ground height relative to the region origin */
    int32_t seed;                 /**< Seed of this region */
});

/** Dimensions and seed of a generated span */
ECS_STRUCT(PcgSpan, {
    float length;       /**< Distance along the path */
    float width;        /**< Width at the midpoint */
    float max_width;    /**< Largest width along the path */
    int32_t seed;       /**< Seed of this span */
});

/** Contact between a host shape and another procedural shape */
ECS_STRUCT(PcgCrossing, {
    ecs_entity_t host;   /**< Entity receiving the contact */
    ecs_entity_t other;  /**< Entity meeting the host */
    float angle;         /**< Angle of the other shape relative to the host in radians */
    float width;         /**< Width of the other section */
    float height;        /**< Height of the other section */
    float span;          /**< Width of the host section */
    float station;       /**< Distance along the host to the contact */
    int32_t side;        /**< Index of the host edge */
    float ground;        /**< Ground height relative to the contact */
    float rise;          /**< Height of the other section's top relative to the contact */
    float water;         /**< Water depth at the contact */
    bool end;            /**< Whether the contact is at an endpoint */
    int32_t seed;        /**< Deterministic seed for this contact */
    int32_t index;       /**< Index of this contact for the pair */
    float other_station; /**< Distance along the other shape to the contact */
    float gap;           /**< Separation between the shapes */
    bool through;        /**< Whether the path continues through the host */
});

/** Dimensions and identity passed to a socket template */
ECS_STRUCT(PcgSocket, {
    float width;        /**< Available width */
    float height;       /**< Available height */
    int32_t index;      /**< Index of the socket */
    int32_t seed;       /**< Seed of this socket */
});

ECS_BITMASK(PcgMeet, {
    MeetCross = 1,
    MeetEnd = 2,
    MeetTouch = 4,
    MeetEdges = 8,
    MeetOverlap = 16,
    MeetNear = 32
});

/** Emit a template where two types of shapes meet */
ECS_STRUCT(PcgContact, {
    ecs_entity_t from;  /**< Type of the host shape */
    ecs_entity_t to;    /**< Type of the other shape */
    ecs_value_t emit;   /**< Value to emit at the contact */
    PcgMeet meet;       /**< Kinds of contact to accept */
    float reach;        /**< Maximum gap before accounting for the other shape's width */
    float reach_width;  /**< Multiple of the other width added to the reach */
    float spacing;      /**< Minimum distance between consecutive contacts */
});

/** Define a socket in the local frame of an entity */
ECS_STRUCT(PcgSocketFrame, {
    ecs_entity_t kind;  /**< Socket category */
    float width;        /**< Width available at the socket */
    float height;       /**< Height available at the socket */
});

/** Place a value at matching sockets */
ECS_STRUCT(PcgAt, {
    ecs_entity_t kind;  /**< Socket category to match */
    ecs_value_t emit;   /**< Value to place */
    bool orient;        /**< Follow the orientation of the socket */
    bool stretch;       /**< Fit the placement to the socket dimensions */
});

/** Split a span into runs by the height of its cross section */
ECS_STRUCT(PcgRuns, {
    float breaks[4];     /**< Height thresholds separating successive choices */
    ecs_value_t emit[5]; /**< Values for the intervals between thresholds */
});

/** Connect compatible sockets with a span */
ECS_STRUCT(PcgLink, {
    ecs_entity_t kind;     /**< Socket category to connect */
    PcgRange length;       /**< Allowed distance between endpoints */
    float facing;          /**< Minimum projection of the link direction onto each socket's
                            *   forward axis */
    float rise;            /**< Maximum height difference between endpoints */
    float sag;             /**< Midpoint drop as a fraction of the span length */
    float sag_max;         /**< Upper limit on the midpoint drop */
    float clearance;       /**< Required space below the link */
    ecs_entity_t avoid[4]; /**< Types of obstacles to avoid */
    float split;           /**< Midpoint height at or below which to use emit_low */
    ecs_value_t emit;      /**< Value for the connecting span */
    ecs_value_t emit_low;  /**< Alternative value for a low span */
});

/** Transform adjustments for generated instances */
ECS_STRUCT(PcgPlacement, {
    float align;         /**< Fraction of the ground tilt to follow */
    PcgRange yaw;        /**< Random rotation about the up axis in degrees */
    PcgRange scale;      /**< Range of uniform scale factors */
    float sink;          /**< Distance to lower an instance into the ground */
    bool water;          /**< Place on the water surface */
    float edge_distance; /**< Distance over which to vary the scale near an edge */
    float edge_scale;    /**< Scale multiplier at the edge */
});

ECS_BITMASK(PcgAvoid, {
    AvoidVolumes = 1,
    AvoidStreets = 2,
    AvoidSlope = 4
});

/** Reserve space for a procedural detail before emitting it */
ECS_STRUCT(PcgClaim, {
    ecs_entity_t group; /**< Group of competing claims */
    vec3 size;          /**< Dimensions of the volume to reserve */
    vec2 pad;           /**< Clearance around the claim */
    int32_t priority;   /**< Higher priorities are considered first */
    float slide;        /**< Maximum sideways movement to find room */
    float merge;        /**< Distance within which adjacent claims may combine */
    bool wrap;          /**< Allow the claim to continue around a corner */
    float grow;         /**< Width added at each growth step */
    int32_t grow_min;   /**< Minimum resulting width in multiples of grow */
    float snap;         /**< Maximum distance to snap to a nearby feature */
    bool force;         /**< Accept the claim without the usual clearance checks */
    PcgAvoid avoid;     /**< Kinds of obstacles to avoid */
    ecs_value_t emit;   /**< Value to emit when the claim succeeds */
});

/** Dimensions awarded to a successful claim */
ECS_STRUCT(PcgClaimed, {
    float width;        /**< Available width */
    float height;       /**< Available height */
    float wrap_width;   /**< Width around the adjacent corner */
});

/** Find a nearby surface to receive a detail */
ECS_STRUCT(PcgAttach, {
    ecs_entity_t types[4]; /**< Surface types eligible for attachment */
    float reach;           /**< Maximum distance to a surface */
    float snap;            /**< Distance within which to snap to the bottom of the surface */
    float slide;           /**< Maximum sideways adjustment */
    PcgRange free;         /**< Vertical interval to keep clear */
    float pad;             /**< Horizontal clearance around the attachment */
    ecs_value_t emit;      /**< Value to emit on a surface */
    ecs_value_t emit_free; /**< Fallback value when no surface is available */
});

/** Information about the surface receiving an attachment */
ECS_STRUCT(PcgAttached, {
    ecs_entity_t type;  /**< Type of the matched surface */
    float top;          /**< Height of the top of the surface */
});

/** Require space around a candidate placement */
ECS_STRUCT(PcgClear, {
    float radius;          /**< Radius of the area to check */
    ecs_entity_t types[8]; /**< Types to keep outside the area */
});

/** Geometry of a footprint edge in the local frame */
ECS_STRUCT(PcgEdge, {
    vec3 start;         /**< First endpoint */
    vec3 end;           /**< Second endpoint */
    float length;       /**< Distance between endpoints */
    float yaw;          /**< Heading of the edge in radians */
    vec3 normal;        /**< Outward normal */
});

/** Local frame of a point on a facade */
ECS_STRUCT(PcgFrame, {
    vec3 position;      /**< Origin of the frame */
    float yaw;          /**< Heading of the facade in radians */
    vec3 normal;        /**< Outward normal */
    float length;       /**< Length of the facade */
});

/** Cross section at a given distance along a path */
ECS_STRUCT(PcgSection, {
    vec3 position;      /**< Point on the path */
    float yaw;          /**< Heading along the path in radians */
    float width;        /**< Width at this point */
    float height;       /**< Height at this point */
});

/** Result of a ray cast against procedural shapes */
ECS_STRUCT(PcgHit, {
    bool hit;            /**< Whether the ray met a shape */
    vec3 position;       /**< Point of intersection */
    vec3 normal;         /**< Surface normal at the intersection */
    float distance;      /**< Distance along the ray */
    ecs_entity_t entity; /**< Entity hit by the ray */
});

/** Nearest point on a procedural shape */
ECS_STRUCT(PcgNear, {
    ecs_entity_t entity; /**< Entity of the nearest shape */
    float distance;      /**< Distance to the shape */
    vec3 position;       /**< Closest point on the boundary */
    vec3 normal;         /**< Normal at the closest point */
    float top;           /**< Upper height of the shape */
    float bottom;        /**< Lower height of the shape */
});

/** Shared boundary of two procedural shapes */
ECS_STRUCT(PcgSeam, {
    bool found;         /**< Whether the shapes share a boundary */
    vec3 position;      /**< Position of the seam */
    float length;       /**< Length of the shared boundary */
    float low;          /**< Lower height of the seam */
    float high;         /**< Upper height of the seam */
});

/** A weighted choice for a placement */
ECS_STRUCT(PcgItem, {
    ecs_value_t emit;   /**< Value to place */
    float weight;       /**< Relative probability of selection */
});

/** An item available for placement along a path */
ECS_STRUCT(PathPlaceItem, {
    ecs_value_t emit;   /**< Value to place */
    float length;       /**< Length occupied along the path */
    float weight;       /**< Relative probability among items of the same length */
});

/** An option of a pcg.Choice: a rule or a prefab and how often it is picked. */
ECS_STRUCT(PcgOption, {
    ecs_entity_t emit;   /**< pcg.Rule entity or prefab, 0 for an unused slot */
    float weight;        /**< Weight among the options, 0 for 1 */
});

/** How a pcg.Place fits an instance to a rectangle element. A rectangle faces its front: the
 * +Z of a fitted instance points out of the front edge and its +X runs along it. */
ECS_ENUM(PcgFit, {
    FitNone,             /**< At the origin of the element with a random yaw, unscaled */
    FitCenter,           /**< At the center of a rectangle, facing its front, unscaled */
    FitStretch           /**< At the center of a rectangle, facing its front, scaled along X and
                          *   Z to fill it: the prefab spans 1 meter along each */
});

/** The axis of a rectangle a pcg.Split divides */
ECS_ENUM(PcgAxis, {
    AxisDepth,           /**< From the front edge to the back edge */
    AxisWidth            /**< Along the front edge, from its left end seen from the front */
});

/** How a pcg.Along puts its items along an edge */
ECS_ENUM(PcgAlongMode, {
    AlongSpacing,       /**< Place items at regular distances */
    AlongFit,           /**< Fit items end to end */
    AlongPoints,        /**< Place items at path points */
    AlongDivide         /**< Divide the available length into equal intervals */
});

/** Marks an entity a rule of the grammar: its children are its productions, in order, each with
 * a pcg.Scatter, Cluster, Place, Choice, Band, Along, Lots, Split, Inset, Stamp or Grade, and
 * optionally a pcg.When that conditions what it emits.
 *
 * @par Stages
 * A pcg.Grade or pcg.Stamp and every production whose rules lead to one is layout: it runs once
 * over the whole region of a bounded pcg.Area and reads the authored heights below the grammar.
 *
 * The other productions are dressing: they run in the chunks once the layout shaped the ground,
 * and read its final heights and materials.
 *
 * A layout production that tests materials or a field is an error that names it. */
extern ECS_TAG_DECLARE(PcgRule);

/** Marks an instance the grammar placed, a named child of its pcg.Area, and the terrain
 * modifiers and areas its layout emitted */
extern ECS_TAG_DECLARE(PcgPlaced);

/** Makes a tag a kind that relations measure distances to, to the disc of radius around each
 * object.
 *
 * Every entity with the tag is an object of the kind, however it got there: placed by hand, an
 * instance of a prefab with the tag, or an instance of a pcg.Place that adds it with kinds.
 *
 * @code
 * Stall { pcg.Kind: {radius: 1.5} }
 * prefab market_stall { Stall }
 * @endcode
 */
ECS_STRUCT(PcgKind, {
    float radius;        /**< Meters of the disc an object is measured by, 0 for a point */
});

/** A distance to the nearest object of a kind that a pcg.When asks for.
 *
 * The kind is a tag with pcg.Kind, a TerrainArea measured from its edge (0 inside), or a Biome
 * for every TerrainArea that draws it. Objects a production places count for the productions of
 * higher strata, so a relation reads what is decided whatever the order chunks load in.
 *
 * A production against its own kind or a cycle of min relations thins its candidates together,
 * the earlier production by path first, then a hash of the id. A cycle with a max is an error.
 *
 * @code
 * pcg.When: {relations: [{kind: House, min: 5, max: 15}, {kind: high_road, min: 2}]}
 * @endcode
 */
ECS_STRUCT(PcgRelation, {
    ecs_entity_t kind;   /**< pcg.Kind tag, TerrainArea or Biome */
    float min;           /**< The nearest object is at least this far, 0 for no limit */
    float max;           /**< An object is within this distance, 0 for no limit */
    float fade;          /**< Meters past a limit over which the density fades instead of
                          *   cutting */
});

/** Points over a region by density and spacing, on a lattice fixed in the world, each handed to
 * emit. Takes a region; today's Scatter.
 *
 * @code
 * groves { pcg.Scatter: {density: 0.05, spacing: 14, mode: ScatterPoisson, emit: Grove} }
 * @endcode
 */
ECS_STRUCT(PcgScatter, {
    float density;          /**< Expected points per 100 square meters */
    float spacing;          /**< Spacing between candidates in meters */
    ScatterMode mode;       /**< Distribution of the candidates */
    int32_t seed;           /**< Seed for the scatter pattern */
    ecs_value_t emit;       /**< Rule or value for each point */
    PcgPlacement placement; /**< How to transform instances */
    float range;            /**< Distance limit for ranged placement */
});

/** A count of points around a point within a radius, each handed to emit. Children that land
 * outside the region are dropped; a chunk keeps the children that land in it, whichever chunk
 * their parent is in. */
ECS_STRUCT(PcgCluster, {
    PcgCount count;         /**< Range of child counts */
    float radius;           /**< Maximum distance from the parent point */
    ecs_value_t emit;       /**< Rule or value for each child */
    PcgPlacement placement; /**< How to transform the children */
});

/** An instance of a weighted prefab at a point: the end of a derivation. Instances are named
 * after their id in the pcg.Area that started the derivation.
 *
 * @code
 * rock { pcg.Place: {items: [{crag_a, 2}, {boulder, 1}], align: 0.7, sink: 0.6, scale: {0.8, 2}} }
 * @endcode
 */
ECS_STRUCT(PcgPlace, {
    PcgItem items[16];      /**< Weighted choices of values to place */
    PcgPlacement placement; /**< How to transform the selected instance */
    PcgFit fit;             /**< How the instance fits its rectangle */
});

/** One of several rules or prefabs by weight, for the element it is given. */
ECS_STRUCT(PcgChoice, {
    PcgOption options[8]; /**< Options with their weights, unused slots 0 */
});

/** The part of a region between two distances inside its edge, handed to emit.
 *
 * @code
 * rim { pcg.Band: {from: 0, to: 6, emit: ForestEdge} }
 * @endcode
 */
ECS_STRUCT(PcgBand, {
    float from;          /**< Meters inside the edge where the band starts */
    float to;            /**< Meters inside the edge where it ends, 0 for no end */
    ecs_entity_t emit;   /**< pcg.Rule run on the band */
});

/** Instances along the edges of a region, or along the line of a region of an open path: items
 * every spacing meters or fitted end to end, and a joint at every corner. An instance runs along
 * its +X with the edge and its +Z faces out of the region, on the final ground.
 *
 * @code
 * fence { pcg.Along: {mode: Fit, items: [{fence_3, 3}, {fence_2, 2}], joint: fence_post} }
 * @endcode
 */
ECS_STRUCT(PcgAlong, {
    PcgAlongMode mode;      /**< How to distribute items along the path */
    PathPlaceItem items[8]; /**< Available items with lengths and weights */
    ecs_value_t joint;      /**< Value to place at joints */
    ecs_value_t segment;    /**< Value to emit for a segment */
    float spacing;          /**< Distance between regularly spaced items */
    float inset;            /**< Distance to inset the placement from the edge */
    bool inside;            /**< Place on the inside of the boundary */
    bool open_front;        /**< Leave the front edge empty */
    PcgPlacement placement; /**< How to transform each instance */
    PcgRange offset;        /**< Range of offsets from the path */
    PcgRange jitter;        /**< Range of shifts along the path */
    float chance;           /**< Probability of a placement */
    bool caps;              /**< Include the end caps */
});

/** Oriented rectangles along the frontage of roads, each handed to emit, whose front edge faces
 * the road, along both sides of each road at setback meters from its edge.
 *
 * Their widths and depths are random; a lot is kept when it lies inside the region, off every
 * road and clear of the lots before it. Without roads they run along the edges of the region.
 *
 * A road is an entity with a TerrainArea, whose width is that of the road, or with a Path2D or
 * Path3D.
 *
 * @code
 * lots { pcg.Lots: {along: [high_road], width: {8, 14}, depth: {14, 22}, setback: 1.5, emit: Lot} }
 * @endcode
 */
ECS_STRUCT(PcgLots, {
    ecs_vec(ecs_entity_t) along; /**< The roads, empty for the edges of the region */
    PcgRange width;       /**< Meters along the frontage, default {10, 10} */
    PcgRange depth;       /**< Meters away from the road, default {16, 16} */
    float setback;       /**< Meters between the edge of a road and the front of its lots */
    float gap;           /**< Meters between two lots along a road */
    ecs_entity_t emit;   /**< pcg.Rule run on every lot */
});

/** A part of a pcg.Split: a size in meters, or a share of what the sized parts leave */
ECS_STRUCT(PcgSplitPart, {
    float size;          /**< Meters along the axis, 0 for a flexible part */
    float flex;          /**< Share of the meters left among the flexible parts, 0 for 1 */
    ecs_entity_t emit;   /**< pcg.Rule run on the part, 0 for none */
});

/** Parts of a rectangle along an axis, as in a CGA split grammar, each handed to its emit. Sized
 * parts come first in order; a part past the end of the rectangle is dropped.
 *
 * @code
 * parts { pcg.Split: {axis: Depth, parts: [{size: 9, emit: HouseSite}, {emit: Yard}]} }
 * @endcode
 */
ECS_STRUCT(PcgSplit, {
    PcgAxis axis;        /**< The axis, default AxisDepth */
    PcgSplitPart parts[8]; /**< The parts from the front or the left, unused slots without emit,
                          *   size and flex */
});

/** The region shrunk by margin meters, handed to emit. A rectangle stays a rectangle, each edge
 * moved in by margin and its own extra meters. */
ECS_STRUCT(PcgInset, {
    float margin;        /**< Meters every edge moves in */
    float front;         /**< Meters the front edge of a rectangle moves in beyond margin */
    float back;          /**< Meters the back edge moves in beyond margin */
    float sides;         /**< Meters the left and right edges move in beyond margin */
    ecs_entity_t emit;   /**< pcg.Rule run on the smaller region */
});

/** A TerrainArea the layout emits on a rectangle, the region of the pcg.Area or a disc around a
 * point: a dirt yard, paving, a worn spot under a bench. It is a child of the pcg.Area named
 * after its id, above the areas of the pcg.Area entity, and draws biome.
 *
 * @code
 * ground { pcg.Stamp: {biome: yard_dirt, falloff: 1} }
 * @endcode
 */
ECS_STRUCT(PcgStamp, {
    ecs_entity_t biome;  /**< Biome the area draws */
    float falloff;       /**< Meters across its edge over which it fades, default 1 */
    AreaNoise edge_noise; /**< Makes its edge ragged */
    float opacity;       /**< Factor of its coverage, default 1 */
    AreaMode mode;       /**< How it composites, default AreaOver */
    int32_t priority;    /**< Order among its siblings */
    bool keep_all;       /**< Every material below shows through the gaps of its biome */
    float grow;          /**< Meters its shape extends beyond the element, negative to shrink */
    float radius;        /**< Radius of the disc around a point, default 1 */
});

/** A TerrainModifier the layout emits on a rectangle, the region of the pcg.Area or a disc around
 * a point: a flattened lot, a terrace. It is a child of the pcg.Area named after its id.
 *
 * It sits above the authored modifiers of the terrain; a target of the ground reads the authored
 * heights at the middle of the element, so grades never read each other.
 *
 * @code
 * level { pcg.Grade: {op: ModifierFlatten, target: TargetGround, falloff: 2} }
 * @endcode
 */
ECS_STRUCT(PcgGrade, {
    TerrainModifierOp op; /**< What it does, default ModifierFlatten */
    TerrainModifierTarget target; /**< Height of a flatten, default TargetGround */
    float height;        /**< Meters added to the target, of ModifierAdd the meters it raises */
    float falloff;       /**< Meters outside the shape over which it fades, default 2 */
    float bank;          /**< Steepest slope of the fade in degrees, 0 for the falloff alone */
    TerrainModifierLimit limit; /**< Which way a flatten moves the ground */
    float smooth;        /**< Radius of a ModifierSmooth */
    float strength;      /**< Factor of the effect, default 1 */
    float grow;          /**< Meters its shape extends beyond the element, negative to shrink */
    float radius;        /**< Radius of the disc around a point, default 1 */
});

/** The condition of a production on what it emits, as a weight of 0 to 1 that thins the
 * density: the product of the ranges that are set, the material weight and chance.
 *
 * Slope is in degrees, height in meters of the ground, edge in meters inside the edge of the
 * region the point lies in (unlimited for a region without a shape), field a channel of the masks
 * of the ground Terrain. A production of the layout reads the authored heights.
 *
 * With tiles, kinds and exclude_kinds weigh by the kind of the tile of a TileTerrain under the
 * point as Scatter does: 1 on a tile that passes, fading over kind_edge around them, 0 on a tile
 * of an excluded kind. Only a GPU area reads them.
 *
 * @code
 * pcg.When: {slope: {min: 40, max: 90, fade: 6}, materials: [rock, scree], material_min: 0.4}
 * @endcode
 */
ECS_STRUCT(PcgWhen, {
    PcgRange slope;                  /**< Allowed ground slope in degrees */
    PcgRange height;                 /**< Allowed ground height in meters */
    ecs_vec(ecs_entity_t) materials; /**< Materials whose weights to sum */
    float material_min;              /**< Minimum combined material weight */
    PcgRange edge;                   /**< Distance inside the region boundary */
    int32_t field;                   /**< Channel of the terrain mask */
    PcgRange field_range;            /**< Allowed values of the selected channel */
    float chance;                    /**< Probability of accepting a candidate */
    ecs_vec(PcgRelation) relations;  /**< Distance tests against other features */
    ecs_entity_t tiles;              /**< Tile terrain to sample */
    ecs_entity_t kinds[8];           /**< Tile kinds to accept */
    ecs_entity_t exclude_kinds[8];   /**< Tile kinds to reject */
    float kind_edge;                 /**< Distance over which to fade at tile boundaries */
    PcgRange water;                  /**< Allowed water depth in meters */
    ecs_entity_t within;             /**< Shape that must contain the point */
    bool claims;                     /**< Check reserved space when testing the point */
});

/** Model alternatives selected by a stable placement identity */
ECS_STRUCT(PcgVariants, {
    ecs_vec(ecs_entity_t) models; /**< Models to choose from */
});

/** Remove placements covered by an exclusion shape */
ECS_STRUCT(PcgExclude, {
    ecs_entity_t type;          /**< Component type identifying affected placement areas */
    ecs_vec(char*) skip;        /**< Area names to skip */
    ecs_vec(ecs_entity_t) keep; /**< Prefabs allowed to remain inside the shape */
});

/** Starts a rule on a region and makes the instances of its derivations, named children of the
 * entity named after their id.
 *
 * Use shape, then TerrainArea's shape, then the entity's Path2D, Path3D, Ellipse or Rectangle. Use
 * loaded ChunkGrid cells (possibly unbounded) or squares of side chunk over the shape. Each chunk
 * evaluates only its own placements.
 *
 * @par Materials
 * With materials, the productions on TerrainMaterial entities of the ground run over the region
 * too, wherever the material has weight, with the weight as their density: a production
 * component on the material entity or on its children, in order.
 *
 * @par Change
 * A chunk evaluates again when the rules, the area, its shape or the ground under it change, and
 * diffs by id: an instance whose id and prefab stay keeps its entity and what is set on it, the
 * engine owns its IsA, Position, Rotation and Scale. A script that declares an instance by its
 * name (area { p0123456789abcdef { Rgb: ... } }) keeps that override while the id is gone.
 *
 * @par Layout
 * The layout productions of the rules run once over the whole region, which must have a shape,
 * and emit their terrain modifiers and areas as children of the entity, which must be below its
 * ground Terrain. Placement waits until those resolved on the ground, so an instance placed on a
 * lot stands on its graded height.
 *
 * @par Budget
 * A grid shares its budget_ms with the evaluations, else the area has a budget_ms of its own.
 * Positions assume that the entity and its ancestors are neither rotated nor scaled.
 *
 * @code
 * north_wood {
 *   Path2D: {start: {120, 40}, closed: true, segments: [...]}
 *   TerrainArea: {biome: forest}
 *   pcg.Area: {rule: Forest, seed: 1001}
 * }
 * wilds { ChunkGrid: {cell_size: {64, 0, 64}, levels: [256]}  pcg.Area: {rule: Crags, seed: 5} }
 * @endcode
 */
ECS_STRUCT(PcgArea, {
    ecs_entity_t rule;   /**< Root rule for the region */
    int32_t seed;        /**< Seed for the derivations */
    ecs_entity_t ground; /**< Terrain supplying heights and materials */
    ecs_entity_t shape;  /**< Shape bounding the placement area */
    bool materials;      /**< Also evaluate rules on the ground materials */
    float chunk;         /**< Side length of a placement chunk in meters */
    float budget_ms;     /**< Time budget for evaluation per frame in milliseconds */
    int32_t cap;         /**< Maximum number of placements */
    bool gpu;            /**< Evaluate supported placements on the GPU */
    float entity_radius; /**< Radius around a focus in which to create entities */
    int32_t order;       /**< Order for resolving overlapping areas */
    bool exclusive;      /**< Exclude space claimed by earlier exclusive areas */
});

/** How the instances of a prefab that a pcg.Area places on the GPU exist */
ECS_ENUM(PcgInstanceMode, {
    InstanceAuto,        /**< Decided from what the prefab holds: visual when it is only static
                          *   meshes, hybrid when it has meshes and anything else, else entity */
    InstanceVisual,      /**< Drawn from the records without entities */
    InstanceHybrid,      /**< Entities within PcgArea.entity_radius of a focus, drawn from the
                          *   records beyond it */
    InstanceEntity       /**< Entities within PcgArea.entity_radius of a focus, not drawn
                          *   beyond it */
});

/** On a prefab, how the instances a pcg.Area places on the GPU exist */
ECS_STRUCT(PcgInstancing, {
    PcgInstanceMode mode; /**< How its instances exist */
});

/** What the evaluations of a pcg.Area did, written by the engine next to it */
ECS_STRUCT(PcgStatus, {
    int32_t instances;   /**< Instances of the area */
    int32_t chunks;      /**< Chunks of the area */
    int32_t pending;     /**< Chunks waiting for an evaluation */
    int32_t waiting;     /**< Of the pending chunks or tiles, those waiting for what they
                          *   read */
    int32_t candidates;  /**< Candidates of the scatters of the chunks evaluated last */
    int32_t thinned;     /**< Of them, removed by the density or the spacing */
    int32_t filtered;    /**< Of them, removed by a pcg.When or where the ground is unknown */
    int32_t evaluations; /**< Chunk evaluations since the area was added */
    int32_t created;     /**< Instances created by the evaluations of this frame */
    int32_t deleted;     /**< Instances deleted by the evaluations of this frame */
    bool invalid;        /**< The region, the rule or a production is not valid, or the
                          *   relations of its productions form a cycle with a max */
    int32_t strata;      /**< Highest stratum of its productions, 0 without relations */
    int32_t cached;      /**< Chunks of lower strata evaluated without instances this frame */
    float time_ms;       /**< Milliseconds of the evaluations of this frame */
    int32_t modifiers;   /**< Terrain modifiers its layout emitted */
    int32_t areas;       /**< Terrain areas its layout emitted */
    bool layout;         /**< Its layout is evaluated and what it emitted shaped the ground */
    bool unavailable;    /**< It places on a Terrain in a world without a GPU backend, which
                          *   places nothing and waits for nothing */
});

/** Get the instance of a pcg.Area with an id.
 *
 * @param world The world
 * @param area The pcg.Area entity
 * @param id The id of the instance
 * @return The instance, 0 when the area has none with the id
 */
ecs_entity_t box_pcg_instance(
    const ecs_world_t *world,
    ecs_entity_t area,
    uint64_t id);

/** Get the id of an instance a pcg.Area placed, from its name.
 *
 * @param world The world
 * @param instance The instance
 * @return The id, 0 for an entity that is not an instance
 */
uint64_t box_pcg_instance_id(
    const ecs_world_t *world,
    ecs_entity_t instance);

/** Find the nearest instance a pcg.Area placed on the GPU along a ray, whether an entity or only
 * drawn from its records, by the bounds of the meshes of its prefab.
 *
 * @param world The world
 * @param origin Origin of the ray in world space
 * @param dir Direction of the ray, normalized
 * @param max_distance Farthest distance along the ray
 * @param area Receives the pcg.Area entity, 0 for none
 * @param id Receives the id of the instance
 * @param distance Receives the distance along the ray, may be NULL
 * @return Whether an instance was hit
 */
bool box_pcg_pick_instance(
    const ecs_world_t *world,
    const double origin[3],
    const float dir[3],
    double max_distance,
    ecs_entity_t *area,
    uint64_t *id,
    double *distance);

/** Find the nearest GPU placement along a ray outside an ignored subtree.
 *
 * @param world The world
 * @param origin Origin of the ray in world space
 * @param dir Normalized direction of the ray
 * @param max_distance Farthest distance along the ray
 * @param ignore Skip areas on or below this entity, or zero to test every area
 * @param area Receives the area of the nearest hit, or zero if none
 * @param id Receives the instance identifier
 * @param distance Receives the distance along the ray, may be NULL
 * @return Whether the ray hit an instance
 */
bool box_pcg_pick_instance_except(
    const ecs_world_t *world,
    const double origin[3],
    const float dir[3],
    double max_distance,
    ecs_entity_t ignore,
    ecs_entity_t *area,
    uint64_t *id,
    double *distance);

/** Make an instance a pcg.Area placed on the GPU an entity that stays while its tile is in the
 * rings, as when it is selected or edited: what is set on it is an override.
 *
 * @param world The world
 * @param area The pcg.Area entity
 * @param id The id of the instance
 * @return The entity, 0 when the area has no such record in its rings
 */
ecs_entity_t box_pcg_promote(
    ecs_world_t *world,
    ecs_entity_t area,
    uint64_t id);

ecs_vec_t box_pcg_rect(float width, float depth);
PcgEdge box_pcg_edge(const ecs_vec_t *footprint, int32_t side);
Position box_pcg_along(PcgEdge edge, float t, float y);
PcgFrame box_pcg_facade(const ecs_vec_t *footprint, bool round, int32_t side, float u, float y);
int32_t box_pcg_pick(int32_t seed, int32_t count);
float box_pcg_rand(float i, float j);
PcgSection box_pcg_section(ecs_world_t *world, ecs_entity_t span, float station);
float box_pcg_water(ecs_world_t *world, vec3 position);
PcgHit box_pcg_raycast(ecs_world_t *world, ecs_entity_t type, vec3 from, vec3 dir);
PcgNear box_pcg_nearest(ecs_world_t *world, ecs_entity_t type, vec3 position, float radius);
PcgSeam box_pcg_seam(ecs_world_t *world, ecs_entity_t a, ecs_entity_t b);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
