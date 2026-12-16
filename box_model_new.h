#ifndef BOX_MODEL_NEW_H
#define BOX_MODEL_NEW_H

#include <box/geometry.h>
#include <box/terrain.h>
#include <box/pcg.h>

ECS_STRUCT(PcgRegion, {
    ecs_vec(PlanPoint) footprint;
    bool round;
    float width;
    float depth;
    float grade;
    int32_t seed;
});

ECS_STRUCT(PcgSpan, {
    float length;
    float width;
    float max_width;
    int32_t seed;
});

ECS_STRUCT(PcgCrossing, {
    ecs_entity_t host;
    ecs_entity_t other;
    float angle;
    float width;
    float height;
    float span;
    float station;
    int32_t side;
    float ground;
    float rise;
    float water;
    bool end;
    int32_t seed;
});

ECS_STRUCT(PcgSocket, {
    float width;
    float height;
    int32_t index;
    int32_t seed;
});

ECS_STRUCT(PcgItem, {
    ecs_value_t emit;
    float weight;
});

ECS_BITMASK(PcgMeet, {
    MeetCross = 1 << 0,
    MeetEnd = 1 << 1,
    MeetTouch = 1 << 2,
    MeetEdges = 1 << 3,
    MeetOverlap = 1 << 4
});

ECS_STRUCT(PcgContact, {
    ecs_entity_t from;
    ecs_entity_t to;
    ecs_value_t emit;
    PcgMeet meet;
    float reach;
    float reach_width;
    float spacing;
});

ECS_STRUCT(PcgSocketFrame, {
    ecs_entity_t kind;
    float width;
    float height;
});

ECS_STRUCT(PcgAt, {
    ecs_entity_t kind;
    ecs_value_t emit;
    bool orient;
    bool stretch;
});

ECS_STRUCT(PcgRuns, {
    float breaks[4];
    ecs_value_t emit[5];
});

ECS_STRUCT(PcgLink, {
    ecs_entity_t kind;
    PcgRange length;
    float facing;
    float rise;
    float sag;
    float sag_max;
    float clearance;
    ecs_entity_t avoid[4];
    float split;
    ecs_value_t emit;
    ecs_value_t emit_low;
});

ECS_ENUM(ScatterMode, {
    ScatterJittered,
    ScatterPoisson,
    ScatterRandom
});

ECS_STRUCT(PcgPlacement, {
    float align;
    PcgRange yaw;
    PcgRange scale;
    float sink;
    bool water;
});

ECS_STRUCT(PcgScatter, {
    float density;
    float spacing;
    ScatterMode mode;
    int32_t seed;
    ecs_value_t emit;
    PcgPlacement placement;
    float range;
});

ECS_STRUCT(PcgCluster, {
    PcgCount count;
    float radius;
    ecs_value_t emit;
    PcgPlacement placement;
});

ECS_STRUCT(PcgPlace, {
    PcgItem items[16];
    PcgPlacement placement;
    PcgFit fit;
});

ECS_ENUM(PcgAlongMode, {
    AlongSpacing,
    AlongFit,
    AlongPoints,
    AlongDivide
});

ECS_STRUCT(PathPlaceItem, {
    ecs_value_t emit;
    float length;
    float weight;
});

ECS_STRUCT(PcgAlong, {
    PcgAlongMode mode;
    PathPlaceItem items[8];
    ecs_value_t joint;
    ecs_value_t segment;
    float spacing;
    float inset;
    bool inside;
    bool open_front;
    PcgPlacement placement;
    PcgRange offset;
    PcgRange jitter;
    float chance;
    bool caps;
});

ECS_STRUCT(PcgWhen, {
    PcgRange slope;
    PcgRange height;
    ecs_vec(ecs_entity_t) materials;
    float material_min;
    PcgRange edge;
    int32_t field;
    PcgRange field_range;
    float chance;
    ecs_vec(PcgRelation) relations;
    ecs_entity_t tiles;
    ecs_entity_t kinds[8];
    ecs_entity_t exclude_kinds[8];
    float kind_edge;
    PcgRange water;
    ecs_entity_t within;
    bool claims;
});

ECS_STRUCT(PcgArea, {
    ecs_entity_t rule;
    int32_t seed;
    ecs_entity_t ground;
    ecs_entity_t shape;
    bool materials;
    float chunk;
    float budget_ms;
    int32_t cap;
    bool gpu;
    float entity_radius;
    int32_t order;
    bool exclusive;
});

ECS_BITMASK(PcgAvoid, {
    AvoidVolumes = 1 << 0,
    AvoidStreets = 1 << 1,
    AvoidSlope = 1 << 2
});

ECS_STRUCT(PcgClaim, {
    ecs_entity_t group;
    vec3 size;
    vec2 pad;
    int32_t priority;
    float slide;
    float merge;
    bool wrap;
    float grow;
    int32_t grow_min;
    float snap;
    bool force;
    PcgAvoid avoid;
    ecs_value_t emit;
});

ECS_STRUCT(PcgClaimed, {
    float width;
    float height;
    float wrap_width;
});

ECS_STRUCT(PcgAttach, {
    ecs_entity_t types[4];
    float reach;
    float snap;
    float slide;
    PcgRange free;
    float pad;
    ecs_value_t emit;
    ecs_value_t emit_free;
});

ECS_STRUCT(PcgAttached, {
    ecs_entity_t type;
    float top;
});

ECS_STRUCT(PcgClear, {
    float radius;
    ecs_entity_t types[8];
});

ECS_ENUM(CutoutMode, {
    CutSolid,
    CutProjected
});

ECS_ENUM(CutoutAxis, {
    CutZ,
    CutX,
    CutY
});

ECS_ENUM(CutoutFill, {
    CutOuter,
    CutInner
});

ECS_STRUCT(Cutout, {
    ecs_entity_t target;
    ecs_entity_t shape;
    CutoutMode mode;
    CutoutAxis axis;
    float depth;
    CutoutFill fill;
    float grow;
    bool hidden;
});

ECS_STRUCT(PathPoint, {
    float width;
    float height;
});

ECS_STRUCT(PathPoints, {
    ecs_vec(PathPoint) points;
});

ECS_ENUM(PathSection, {
    SectionFollow,
    SectionOffset,
    SectionUniform
});

ECS_ENUM(PathSegmentKind, {
    PathLine,
    PathCubicBezier,
    PathCatmullRom,
    PathCentripetal
});

ECS_STRUCT(Sweep, {
    ecs_entity_t path;
    ecs_entity_t profile;
    ecs_entity_t contour;
    vec2 scale;
    float taper;
    float roll;
    bool cap_start;
    bool cap_end;
    int32_t segments;
    int32_t rings;
    PathSection section;
});

ECS_STRUCT(Shell, {
    ecs_vec(PlanPoint) footprint;
    bool round;
    int32_t segments;
    float height;
    float thickness;
    ecs_entity_t roof;
});

ECS_STRUCT(Roof, {
    ecs_vec(PlanPoint) footprint;
    bool round;
    int32_t segments;
    RoofForm form;
    float pitch;
    int32_t ridge_edge;
    float overhang;
    float thickness;
    float sag;
    float half_hip;
    float flare;
    int32_t columns;
});

ECS_ENUM(CoursesPattern, {
    CoursesAshlar,
    CoursesRubble,
    CoursesBrick,
    CoursesTimber,
    CoursesPlanks,
    CoursesLattice
});

ECS_STRUCT(Courses, {
    CoursesPattern pattern;
    rgb stone;
    rgb infill;
    rgb frame;
    rgb accent;
    float height;
    float length;
    float jitter;
    float relief;
    float bevel;
    float joint;
    float shade;
    float keep;
    float spacing;
    float brace;
    float floors;
    float margin;
    int32_t seed;
});

ECS_ENUM(TilesPattern, {
    TilesShingle,
    TilesSlate
});

ECS_STRUCT(Tiles, {
    TilesPattern pattern;
    rgb color;
    rgb accent;
    vec2 size;
    float jitter;
    float lift;
    float gap;
    float shade;
    float accent_chance;
    float base_shade;
    int32_t seed;
});

ECS_STRUCT(Foliage, {
    float radius;
    float trunk;
    float trunk_radius;
    int32_t lobes;
    float density;
    vec2 leaf;
    float accent_chance;
    rgb leaves;
    rgb accent;
    rgb wood;
    int32_t seed;
});

ECS_STRUCT(Rock, {
    float radius;
    float height;
    int32_t sides;
    float drop;
    rgb color;
    int32_t seed;
});

ECS_STRUCT(Cloth, {
    float width;
    float height;
    float point;
    float fold;
    int32_t columns;
    int32_t rows;
    float wave;
    int32_t seed;
});

ECS_STRUCT(Plumb, {
    ecs_entity_t types[4];
    bool move;
});

ECS_STRUCT(TerrainWater, {
    ecs_entity_t shape;
    ecs_entity_t material;
    TerrainModifierTarget target;
    float height;
    float width;
    PathSection section;
});

ECS_STRUCT(TerrainModifier, {
    TerrainModifierOp op;
    ecs_entity_t shape;
    float width;
    TerrainModifierTarget target;
    float height;
    float falloff;
    float bank;
    TerrainModifierLimit limit;
    float smooth;
    ecs_entity_t source;
    bool replace;
    float strength;
    int32_t priority;
    AreaNoise edge_noise;
    PathSection section;
});

ECS_STRUCT(TerrainArea, {
    ecs_entity_t shape;
    int32_t channel;
    float width;
    ecs_entity_t mask;
    ecs_entity_t biome;
    int32_t priority;
    float falloff;
    AreaNoise edge_noise;
    float opacity;
    AreaMode mode;
    ecs_vec(ecs_entity_t) keep;
    bool keep_all;
    PathSection section;
});

ECS_STRUCT(PcgEdge, {
    vec3 start;
    vec3 end;
    float length;
    float yaw;
    vec3 normal;
});

ECS_STRUCT(PcgFrame, {
    vec3 position;
    float yaw;
    vec3 normal;
    float length;
});

ECS_STRUCT(PcgSection, {
    vec3 position;
    float yaw;
    float width;
    float height;
});

ECS_STRUCT(PcgHit, {
    bool hit;
    vec3 position;
    vec3 normal;
    float distance;
    ecs_entity_t entity;
});

ECS_STRUCT(PcgNear, {
    ecs_entity_t entity;
    float distance;
    vec3 position;
    vec3 normal;
    float top;
    float bottom;
});

ECS_STRUCT(PcgSeam, {
    bool found;
    vec3 position;
    float length;
    float low;
    float high;
});

BOX_API ecs_vec_t box_pcg_rect(float width, float depth);
BOX_API PcgEdge box_pcg_edge(const ecs_vec_t *footprint, int32_t side);
BOX_API vec3 box_pcg_along(PcgEdge edge, float t, float y);
BOX_API PcgFrame box_pcg_facade(const ecs_vec_t *footprint, bool round, int32_t side, float u, float y);
BOX_API int32_t box_pcg_pick(int32_t seed, int32_t count);
BOX_API float box_pcg_rand(float i, float j);
BOX_API PcgSection box_pcg_section(ecs_world_t *world, ecs_entity_t span, float station);
BOX_API float box_pcg_water(ecs_world_t *world, vec3 position);
BOX_API PcgHit box_pcg_raycast(ecs_world_t *world, ecs_entity_t type, vec3 from, vec3 dir);
BOX_API PcgNear box_pcg_nearest(ecs_world_t *world, ecs_entity_t type, vec3 position, float radius);
BOX_API PcgSeam box_pcg_seam(ecs_world_t *world, ecs_entity_t a, ecs_entity_t b);

#endif
