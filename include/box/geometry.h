/**
 * @file box/geometry.h
 * @brief Primitive shape components; setting one selects a cached mesh and an instance scale.
 *
 * A disabled shape, 2D shape or text draws in no pass until it is enabled, then with its current
 * transform and material. Its children still draw, as flecs does not disable them.
 */

#ifndef BOX_GEOMETRY_H
#define BOX_GEOMETRY_H

#include "types.h"

#ifdef BOX_GEOMETRY_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Application authored mesh.
 *
 * Mesh3 is (OnInstantiate, Inherit): prefab instances share the prefab's value instead of
 * copying it, so editing the prefab's Mesh3 changes every instance that does not override it.
 *
 * An instance overrides the mesh with ecs_set or ecs_ensure; ecs_get_mut on an instance that
 * inherits it returns NULL. Instances lose the mesh when the prefab loses it or is deleted.
 */
ECS_STRUCT(Mesh3, {
    ecs_vec(vec3) vertices;    /**< Vertex positions */
    ecs_vec(vec3) normals;     /**< Vertex normals, empty to derive them per face */
    ecs_vec(vec2) uvs;         /**< Texture coordinates, empty for zeros */
    ecs_vec(uint32_t) indices; /**< Three indices per triangle, empty to draw in order */
    ecs_vec(rgba) colors;      /**< Per vertex color and alpha, one per vertex or empty */
    ecs_vec(vec4) data0;       /**< Per vertex data, channels 0 to 3, one per vertex or empty */
    ecs_vec(vec4) data1;       /**< Per vertex data, channels 4 to 7, one per vertex or empty */
    ecs_vec(vec4) data2;       /**< Per vertex data, channels 8 to 11, one per vertex or empty */
    ecs_vec(vec4) data3;       /**< Per vertex data, channels 12 to 15, one per vertex or
                                *   empty */
});

/** Box with size x, y, z */
ECS_STRUCT(Box, {
    float x; /**< Width */
    float y; /**< Height */
    float z; /**< Depth */
});

/** Rectangle with size x, y in the XY plane */
ECS_STRUCT(Quad, {
    float x; /**< Width */
    float y; /**< Height */
});

/** Isosceles triangle with base x and height y */
ECS_STRUCT(Triangle, {
    float x; /**< Base */
    float y; /**< Height */
});

/** Right triangle with legs x and y */
ECS_STRUCT(RightTriangle, {
    float x; /**< Leg along X */
    float y; /**< Leg along Y */
});

/** Isosceles triangle extruded to depth z */
ECS_STRUCT(TrianglePrism, {
    float x; /**< Base */
    float y; /**< Height */
    float z; /**< Depth */
});

/** Right triangle extruded to depth z */
ECS_STRUCT(RightTrianglePrism, {
    float x; /**< Leg along X */
    float y; /**< Leg along Y */
    float z; /**< Depth */
});

/** Curve over the opening of an Arch */
ECS_ENUM(ArchStyle, {
    ArchRound,   /**< Semicircle, as high as half the opening is wide */
    ArchPointed, /**< Equilateral pointed (gothic) arch of two arcs with the opening as radius */
    ArchFlat     /**< Flat lintel, a rectangular opening */
});

/** Block with size x, y, z and an arched opening through it along Z, centered on X.
 *
 * Opening, springing line and sill scale with the block. The curve stays round in shape units. To
 * keep the crown below the top, lower the springing line first, then narrow the opening. A zero
 * opening makes a plain block.
 */
ECS_STRUCT(Arch, {
    float x;           /**< Width */
    float y;           /**< Height */
    float z;           /**< Depth */
    float opening;     /**< Width of the opening relative to x, default 0.5 */
    float spring;      /**< Height of the springing line, where the curve starts, from the bottom
                        *   relative to y, default 0.5 */
    float sill;        /**< Height of the bottom of the opening relative to y, default 0 for an
                        *   opening down to the ground */
    ArchStyle style;   /**< Curve over the opening, default ArchRound */
    int32_t segments;  /**< Subdivisions of the curve, default 16 */
});

/** Solid panel whose outline is the opening of an Arch, a door, gate or window of size x, y, z
 * facing Z, centered on X. A panel lower than its curve squashes the curve.
 *
 * Its curve is that of an opening x wide, so a panel of the size of an Arch's opening with its
 * style and segments fills it (box_arch_opening). start and end cut a slice of the width in the
 * frame of the whole panel: slices 0..0.5 and 0.5..1 at one position make a double door.
 */
ECS_STRUCT(ArchPanel, {
    float x;           /**< Width of the whole panel */
    float y;           /**< Height of the whole panel, from the bottom to the crown */
    float z;           /**< Thickness */
    float start;       /**< Left edge of the slice relative to x, default 0 */
    float end;         /**< Right edge of the slice relative to x, default 1; an end at or before
                        *   start is the right edge of the panel */
    ArchStyle style;   /**< Curve over the panel, default ArchRound */
    int32_t segments;  /**< Subdivisions of the curve over the whole panel, default 16 */
    float rise;        /**< Height of the arch above its spring line */
});

/** Frame around an arched opening */
ECS_STRUCT(ArchFrame, {
    float x;            /**< Outer width */
    float y;            /**< Outer height */
    float z;            /**< Depth of the frame */
    float thickness;    /**< Width of the border around the opening */
    float rise;         /**< Height of the curve above the straight sides */
    ArchStyle style;    /**< Shape of the arch */
    int32_t segments;   /**< Subdivisions of the curve */
    float ridge;        /**< Depth of the raised ridge */
});

/** Opening of an Arch as it is drawn, after its values are fitted in the block, the result of
 * box_arch_opening and the script function box.geometry.arch_opening(e).
 */
ECS_STRUCT(ArchOpening, {
    bool valid;     /**< Whether the Arch has an opening */
    vec3 position;  /**< Center of the opening in the frame of the Arch */
    float x;        /**< Width of the opening */
    float y;        /**< Height of the opening, from the sill or the bottom to the crown */
});

/** Straight flight of steps filling a box of size x, y, z, rising from the front (+Z) to the
 * back (-Z), all steps of equal height and depth.
 */
ECS_STRUCT(Stairs, {
    float x;          /**< Width */
    float y;          /**< Height */
    float z;          /**< Depth */
    int32_t steps;    /**< Number of steps, default 6 */
    bool soffit;      /**< Sloped underside one step thick parallel to the steps, instead of a
                       *   solid block */
});

/** Flat regular polygon */
ECS_STRUCT(NGon, {
    int32_t sides; /**< Number of sides, default 6, at least 3 */
    float radius;  /**< Circumradius */
});

/** UV sphere */
ECS_STRUCT(Sphere, {
    int32_t segments; /**< Subdivisions around the axis, default 24 */
    bool smooth;      /**< Smooth shading */
    float radius;     /**< Radius */
});

/** Upper half of a UV sphere */
ECS_STRUCT(HemiSphere, {
    int32_t segments; /**< Subdivisions around the axis, default 24 */
    bool smooth;      /**< Smooth shading */
    float radius;     /**< Radius */
});

/** Subdivided icosahedron */
ECS_STRUCT(IcoSphere, {
    int32_t segments; /**< Subdivision level from 0 to 6 */
    bool smooth;      /**< Smooth shading */
    float radius;     /**< Radius */
});

/** Cone along Y */
ECS_STRUCT(Cone, {
    int32_t segments; /**< Subdivisions around the axis, default 24 */
    bool smooth;      /**< Smooth shading */
    float length;     /**< Height */
    float radius;     /**< Base radius */
});

/** Cylinder along Y */
ECS_STRUCT(Cylinder, {
    int32_t segments; /**< Subdivisions around the axis, default 24 */
    bool smooth;      /**< Smooth shading */
    float length;     /**< Height */
    float radius;     /**< Radius */
});

/** Ring in the XZ plane with major radius and tube radius */
ECS_STRUCT(Torus, {
    int32_t segments; /**< Subdivisions around the ring, default 24 */
    int32_t rings;    /**< Subdivisions around the tube, default 12 */
    bool smooth;      /**< Smooth shading */
    float radius;     /**< Major radius */
    float tube;       /**< Tube radius */
});

/** Capsule along Y, length is the cylinder part */
ECS_STRUCT(Capsule, {
    int32_t segments; /**< Subdivisions around the axis, default 24 */
    bool smooth;      /**< Smooth shading */
    float length;     /**< Cylinder length */
    float radius;     /**< Radius */
});

/** Hollow cylinder with wall thickness, arc limits the sweep in radians */
ECS_STRUCT(Tube, {
    int32_t segments; /**< Subdivisions around the axis, default 24 */
    bool smooth;      /**< Smooth shading */
    float length;     /**< Height */
    float radius;     /**< Outer radius */
    float thickness;  /**< Wall thickness */
    float arc;        /**< Sweep angle in radians, 0 for a full circle */
});

/** Truncated cone with separate bottom and top radius */
ECS_STRUCT(Frustum, {
    int32_t segments;    /**< Subdivisions around the axis, default 24 */
    bool smooth;         /**< Smooth shading */
    float length;        /**< Height */
    float radius_bottom; /**< Bottom radius */
    float radius_top;    /**< Top radius */
});

/** Box with rounded edges and corners */
ECS_STRUCT(RoundedBox, {
    float x;          /**< Width */
    float y;          /**< Height */
    float z;          /**< Depth */
    float radius;     /**< Corner radius */
    int32_t segments; /**< Subdivisions per corner rounded up to even, default 4 */
});

/** Rounded edges of a Box, Cylinder, Frustum, Cone, Tube, TrianglePrism, RightTrianglePrism or
 * ProfileExtrusion. Radii are in the units of the shape, whatever its size; radii that do not
 * fit scale down together as in a CSS border-radius.
 *
 * A Box takes radius or its 12 edge radii, a round shape radius or top and bottom for its outer
 * and inner rims (a Cone has its bottom rim only), a prism radius only, and a ProfileExtrusion
 * radius or top and bottom for the edges of its caps around the outline and the holes.
 *
 * It has no effect on other shapes, which have no edges, are flat or authored, round themselves
 * (RoundedBox, BeveledPrism) or are out of scope (HemiSphere, Sweep, Loft, Lathe, the shells).
 * A non-uniform Scale still stretches the rounding, and a clamp wrap smears onto the rims.
 */
ECS_STRUCT(Bevel, {
    float radius;       /**< Radius of every edge, clamped to what fits the shape; when not 0
                         *   the other radii are ignored */
    float top_front;    /**< Box edge between the top (+Y) and the front (+Z), 0 for a sharp
                         *   edge; right is +X */
    float top_back;     /**< Box edge between the top and the back */
    float top_left;     /**< Box edge between the top and the left */
    float top_right;    /**< Box edge between the top and the right */
    float bottom_front; /**< Box edge between the bottom and the front */
    float bottom_back;  /**< Box edge between the bottom and the back */
    float bottom_left;  /**< Box edge between the bottom and the left */
    float bottom_right; /**< Box edge between the bottom and the right */
    float front_left;   /**< Vertical Box edge between the front and the left */
    float front_right;  /**< Vertical Box edge between the front and the right */
    float back_left;    /**< Vertical Box edge between the back and the left */
    float back_right;   /**< Vertical Box edge between the back and the right */
    float top;          /**< Top rims of a round shape, the cap_end edges of a ProfileExtrusion,
                         *   or the top edges of a Box whose own radius is 0 */
    float bottom;       /**< Bottom rims of a round shape, the cap_start edges of a
                         *   ProfileExtrusion, or the bottom edges of a Box whose own radius is 0 */
    int32_t segments;   /**< Subdivisions per rounded edge, rounded up to even on a Box and a
                         *   prism, default 4 */
});

/** Flat star polygon in the XY plane, the worked example of the shape registry */
ECS_STRUCT(Star, {
    int32_t points; /**< Points of the star, at least three */
    float inner;    /**< Inner radius relative to the outer one, default 0.45 */
    float radius;   /**< Outer radius */
});

/** Region of a parametric surface, addressed by SurfaceAttachment and box_surface_evaluate.
 *
 * Each region spans u and v in 0..1. The rims join the outer and inner wall of a partial shell
 * with thickness and rims at the u and v ends of its angle ranges.
 */
ECS_ENUM(SurfaceRegion, {
    SurfaceOuter,  /**< Outer wall */
    SurfaceInner,  /**< Inner wall: the wall of a thick shell, the holes or the Lathe inner */
    SurfaceStart,  /**< Start cap: start of a Sweep path or Lathe profile, first Loft section,
                    *   bottom of an extrusion or prism */
    SurfaceEnd,    /**< End cap, opposite of SurfaceStart */
    SurfaceUMin,   /**< Rim at u 0 */
    SurfaceUMax,   /**< Rim at u 1 */
    SurfaceVMin,   /**< Rim at v 0 */
    SurfaceVMax    /**< Rim at v 1 */
});

/** Kind of a path segment */
ECS_ENUM(PathSegmentKind, {
    PathLine,           /**< Straight segment */
    PathCubicBezier,    /**< Cubic curve with two control points */
    PathCatmullRom,     /**< Uniform Catmull-Rom spline */
    PathCentripetal     /**< Centripetal Catmull-Rom spline */
});

/** How a closed path returns to its first point */
ECS_ENUM(PathClosure, {
    PathCloseAuto,      /**< Continue a spline or close with a straight segment */
    PathCloseLine,      /**< Close with a straight segment */
    PathCloseCurved     /**< Close with a centripetal Catmull-Rom segment */
});

/** Segment of a Path2D that continues from the end of the previous segment */
ECS_STRUCT(PathSegment2D, {
    PathSegmentKind kind; /**< Line, cubic Bezier or Catmull-Rom */
    vec2 end;             /**< End point */
    vec2 control1;        /**< First control point of a cubic Bezier */
    vec2 control2;        /**< Second control point of a cubic Bezier */
});

/** Segment of a Path3D that continues from the end of the previous segment */
ECS_STRUCT(PathSegment3D, {
    PathSegmentKind kind; /**< Line, cubic Bezier or Catmull-Rom */
    vec3 end;             /**< End point */
    vec3 control1;        /**< First control point of a cubic Bezier */
    vec3 control2;        /**< Second control point of a cubic Bezier */
});

/** 2D path asset of a profile, contour or lathe, inherited by instances.
 *
 * A path needs at least one segment and finite points. A closed path whose last segment does not
 * end at the start gets one back to it, Catmull-Rom after Catmull-Rom, else a line. Profiles sample
 * a curved segment in 16 steps, or in the segments of the Sweep or Loft that uses them.
 */
ECS_STRUCT(Path2D, {
    vec2 start;                     /**< Start point */
    ecs_vec(PathSegment2D) segments; /**< Segments, in order */
    bool closed;                    /**< The path loops back to its start */
    bool quadratic_ends;            /**< Use quadratic ends on an open spline */
    PathClosure closing;            /**< How to join the final point to the start */
});

/** 3D path asset that a Sweep follows, inherited by instances.
 *
 * A path needs at least one segment and finite points. A closed path whose last segment does
 * not end at the start gets a segment back to it: Catmull-Rom when the last segment is
 * Catmull-Rom, otherwise a line. Every segment resolves to a cubic Bezier.
 */
ECS_STRUCT(Path3D, {
    vec3 start;                     /**< Start point */
    ecs_vec(PathSegment3D) segments; /**< Segments, in order */
    bool closed;                    /**< The path loops back to its start */
    bool quadratic_ends;            /**< Use quadratic ends on an open spline */
    PathClosure closing;            /**< How to join the final point to the start */
});

/** How the cutter defines the volume to remove */
ECS_ENUM(CutoutMode, {
    CutSolid,           /**< Use the volume of the cutting shape */
    CutProjected        /**< Project the cutting profile along an axis */
});

/** Local axis of a projected cut */
ECS_ENUM(CutoutAxis, {
    CutZ,               /**< Project along Z */
    CutX,               /**< Project along X */
    CutY                /**< Project along Y */
});

/** Which side of the cutting profile to use */
ECS_ENUM(CutoutFill, {
    CutOuter,           /**< Use the outer contour */
    CutInner            /**< Use the inner contour */
});

/** Remove the volume of one shape from another */
ECS_STRUCT(Cutout, {
    ecs_entity_t target; /**< Entity whose geometry is cut */
    ecs_entity_t shape;  /**< Entity supplying the cutting shape */
    CutoutMode mode;     /**< How to form the cutting volume */
    CutoutAxis axis;     /**< Direction of a projected cut */
    float depth;         /**< Extent of the cut along the projection axis */
    CutoutFill fill;     /**< Contour used for a hollow cutter */
    float grow;          /**< Amount to expand the cutting shape */
    bool hidden;         /**< Hide the cutter itself */
});

/** Dimensions of a cross section at a path point */
ECS_STRUCT(PathPoint, {
    float width;        /**< Width at this point */
    float height;       /**< Height at this point */
});

/** Cross sections along a path */
ECS_STRUCT(PathPoints, {
    ecs_vec(PathPoint) points; /**< Dimensions in path point order */
});

/** How path dimensions affect a cross section */
ECS_ENUM(PathSection, {
    SectionFollow,      /**< Follow the dimensions at each point */
    SectionOffset,      /**< Adjust width from the initial width and offset by height */
    SectionUniform      /**< Ignore changes in path dimensions */
});

/** Sweeps a profile along a Path3D, with u around the profile and v along the path.
 *
 * The profile x follows a rotation minimizing frame that starts at cross(up, tangent), up being
 * +Y (+X for a path along Y), and its y the binormal, so along a horizontal path the profile y
 * points down. The scale, taper and roll apply to the profile, taper and roll linearly.
 *
 * The walls map u and v by arc length, around the profile and along the path, the caps the
 * profile x and y. With a MappingObject TextureMapping they are lengths in the units of the path
 * over the mapping size instead, so a road gets a texture density in meters.
 */
ECS_STRUCT(Sweep, {
    ecs_entity_t path;    /**< Path3D that the profile follows */
    ecs_entity_t profile; /**< Path2D to sweep along the path */
    ecs_entity_t contour; /**< Alternative to a profile for an open contour */
    vec2 scale;           /**< Scale along the two profile axes */
    float taper;          /**< Change in scale over the length of the path */
    float roll;           /**< Twist around the path in radians */
    bool cap_start;       /**< Close the start of the sweep */
    bool cap_end;         /**< Close the end of the sweep */
    int32_t segments;     /**< Subdivisions around the profile */
    int32_t rings;        /**< Subdivisions along the path */
    PathSection section;  /**< How the sweep uses PathPoints */
});

/** Section of a Loft: a profile placed in 3D */
ECS_STRUCT(LoftSection, {
    ecs_entity_t profile; /**< Entity with a Profile2D, its x on X and its y on Z */
    vec3 offset;          /**< Position of the section, applied after the rotation */
    vec3 rotation;        /**< Rotation of the section in radians, as Rotation */
    vec2 scale;           /**< Scale of the profile x and y, default 1, 1 */
});

/** Surface through two or more sections, linearly interpolated between neighbors.
 *
 * Every section profile must have the same number of points and holes as the first. The u
 * coordinate runs around the profile and v from the first to the last section.
 */
ECS_STRUCT(Loft, {
    ecs_vec(LoftSection) sections; /**< Sections in order, at least two */
    bool cap_start;                /**< Close the first section */
    bool cap_end;                  /**< Close the last section */
    int32_t segments;              /**< Steps of each curved segment of the profiles, default
                                    *   16, clamped to 1..64 */
    int32_t rings;                 /**< Steps from the first to the last section, default 24,
                                    *   clamped to 3..256 */
});

/** Revolves a Path2D about the Y axis, its x the radius and its y the height.
 *
 * The u coordinate runs a full turn around the axis and v along the profile. The caps close
 * the ends of the profile toward the axis, or toward the inner profile when it has one.
 */
ECS_STRUCT(Lathe, {
    ecs_entity_t profile; /**< Entity with the Path2D of the outer wall */
    ecs_entity_t inner;   /**< Entity with the Path2D of the inner wall, 0 for none */
    bool cap_start;       /**< Close the start of the profile */
    bool cap_end;         /**< Close the end of the profile */
    int32_t segments;     /**< Steps around the axis, default 32, clamped to 3..256 */
    int32_t rings;        /**< Steps along the profile, default 24, clamped to 3..256 */
});

/** Part of an ellipsoid between two longitudes and two latitudes, centered on the origin.
 *
 * Longitude, the u coordinate, turns in the XZ plane from +X toward +Z; latitude, v, rises
 * from the equator toward +Y. With thickness the shell gets an inner wall and optional rims.
 */
ECS_STRUCT(EllipsoidShell, {
    vec3 radius;           /**< Radius along X, Y and Z */
    float longitude_start; /**< Start longitude in radians */
    float longitude_end;   /**< End longitude in radians */
    float latitude_start;  /**< Start latitude in radians */
    float latitude_end;    /**< End latitude in radians */
    float thickness;       /**< Wall thickness, 0 for a single surface, clamped to
                            *   the smallest radius */
    bool rims;             /**< Close the ends of the angle ranges of a shell with thickness */
    int32_t segments;      /**< Steps along the longitude, default 32, clamped to 3..256 */
    int32_t rings;         /**< Steps along the latitude, default 24, clamped to 3..256 */
});

/** Part of a torus about the Y axis between two ring angles and two tube angles.
 *
 * The ring angle, u, turns in the XZ plane from +X toward +Z; the tube angle, v, turns around
 * the tube from its outside toward +Y. With thickness the shell gets an inner wall and rims.
 */
ECS_STRUCT(TorusShell, {
    float radius;      /**< Distance from the axis to the center of the tube */
    float tube;        /**< Radius of the tube */
    float ring_start;  /**< Start angle around the axis in radians */
    float ring_end;    /**< End angle around the axis in radians */
    float tube_start;  /**< Start angle around the tube in radians */
    float tube_end;    /**< End angle around the tube in radians */
    float thickness;   /**< Wall thickness, 0 for a single surface, clamped to the tube */
    bool rims;         /**< Close the ends of the angle ranges of a shell with thickness */
    int32_t segments;  /**< Steps around the axis, default 32, clamped to 3..256 */
    int32_t rings;     /**< Steps around the tube, default 24, clamped to 3..256 */
});

/** Prism over a strictly convex triangle or quad footprint with beveled edges.
 *
 * The footprint x lies on X and its y on Z, extruded along Y centered on the origin. Toward the
 * top the footprint shrinks by inset and shifts by offset; u runs around it and v up the side.
 */
ECS_STRUCT(BeveledPrism, {
    ecs_vec(vec2) footprint; /**< Three or four corners, in either winding */
    float depth;             /**< Height along Y */
    float inset;             /**< Distance the top edges move inward, at least 0 */
    vec2 offset;             /**< Shift of the top in X and Z */
    float bevel;             /**< Bevel size of the top and bottom edges, clamped to depth / 2 */
});

/** 2D profile asset: a closed outer Path2D with closed Path2D holes, inherited by instances */
ECS_STRUCT(Profile2D, {
    ecs_entity_t outer;          /**< Entity with the closed Path2D of the outline */
    ecs_vec(ecs_entity_t) holes; /**< Entities with the closed Path2D of each hole */
});

/** Extrudes a Profile2D along Y, centered on the origin, its x on X and its y on Z.
 *
 * The u coordinate runs around the profile and v from the bottom to the top.
 *
 * Its parametric surface ignores a Bevel, so an attachment on a cap lands on the unbeveled cap.
 */
ECS_STRUCT(ProfileExtrusion, {
    ecs_entity_t profile; /**< Entity with the Profile2D */
    float depth;          /**< Height along Y */
    bool cap_start;       /**< Close the bottom */
    bool cap_end;         /**< Close the top */
    bool smooth;          /**< Smooth shading, corners of the profile stay sharp */
});

/** Color and material of a region of a parametric surface */
ECS_STRUCT(SurfaceMaterial, {
    rgba color;      /**< Multiplied with the color of the shape, default opaque white */
    float metallic;  /**< Metallic of the region, replaces the shape's */
    float roughness; /**< Roughness of the region, replaces the shape's */
});

/** Materials per region of the parametric surface of the entity.
 *
 * Constructed with opaque white and the default metallic and roughness for every region.
 */
ECS_STRUCT(SurfaceMaterials, {
    SurfaceMaterial outer; /**< SurfaceOuter */
    SurfaceMaterial inner; /**< SurfaceInner */
    SurfaceMaterial rim;   /**< SurfaceUMin, SurfaceUMax, SurfaceVMin and SurfaceVMax */
    SurfaceMaterial cap;   /**< SurfaceStart and SurfaceEnd */
});

/** Places the entity on the parametric surface of the shape of another entity.
 *
 * The entity gets a ManualTransform; the engine writes its WorldTransform when the attachment, its
 * Scale or the target's shape or transform change, every frame for a dynamic target: Z along the
 * surface normal, X along the u tangent, then rotation and its Scale.
 */
ECS_STRUCT(SurfaceAttachment, {
    ecs_entity_t target;   /**< Entity with the parametric shape */
    SurfaceRegion region;  /**< Region of the surface */
    float u;               /**< First surface coordinate, 0..1 */
    float v;               /**< Second surface coordinate, 0..1 */
    float offset;          /**< Distance along the surface normal */
    vec3 rotation;         /**< Euler rotation in radians relative to the surface frame */
});

/** Number of vectors in box_surface_data_t.p */
#define BOX_SURFACE_VECTORS 24

/** Parameters of a parametric surface, evaluated on the CPU and by the shaders */
typedef struct box_surface_data_t {
    vec4 p[BOX_SURFACE_VECTORS]; /**< Parameter vectors, p[0][0] is the surface kind, 0 for none */
    vec4 *assets;                /**< Further vectors such as path segments and profile
                                  *   points, indexed from BOX_SURFACE_VECTORS, NULL for none */
    int32_t asset_count;         /**< Number of vectors in assets */
} box_surface_data_t;

/** Point on a parametric surface in the local space of the shape */
typedef struct box_surface_sample_t {
    vec3 position; /**< Position */
    vec3 normal;   /**< Unit normal pointing out of the surface */
    vec3 tangent;  /**< Unit tangent along u */
} box_surface_sample_t;

/** Evaluate a point on the parametric surface of the shape of an entity.
 *
 * @param world The world
 * @param entity The entity with the parametric shape
 * @param region The region of the surface
 * @param u The first surface coordinate, 0..1
 * @param v The second surface coordinate, 0..1
 * @param sample The sample to fill, scaled by the instance scale of the shape
 * @return True when the entity has the region and u, v lie on it, false otherwise
 */
bool box_surface_evaluate(
    const ecs_world_t *world,
    ecs_entity_t entity,
    SurfaceRegion region,
    float u,
    float v,
    box_surface_sample_t *sample);

/** Filled rectangle in the XY plane, centered on the origin and facing +Z.
 *
 * The 2D shapes (Rect, Circle, Line, Polygon2D) are quads shaded with an analytic signed
 * distance, so their edges stay crisp at any scale, distance and angle; Rect, Circle and Line
 * share one instanced batch, the polygons another.
 *
 * They are unlit: the color is the Rgb times the albedo texture plus the emission. Overlapping
 * 2D shapes at the same depth draw over each other in the order of their batch.
 */
ECS_STRUCT(Rect, {
    float width;  /**< Width */
    float height; /**< Height */
});

/** Filled disc in the XY plane, centered on the origin and facing +Z */
ECS_STRUCT(Circle, {
    float radius; /**< Radius */
});

/** Line segment in the XY plane with square ends, in the local space of the entity */
ECS_STRUCT(Line, {
    float x1;    /**< X of the start */
    float y1;    /**< Y of the start */
    float x2;    /**< X of the end */
    float y2;    /**< Y of the end */
    float width; /**< Width across the segment, default 1 */
});

/** Filled 2D polygon in the XY plane from a Path2D outline, in the local space of the entity.
 *
 * The path entity holds a closed Path2D, a Profile2D with holes, or a Path3D seen from above, its
 * points sampled as profiles do, times the scale plus the offset. The fill follows the even-odd
 * rule; an open Path2D draws a stroke of the width with round joins and ends instead.
 *
 * Shaded like Rect, Circle and Line with an analytic signed distance, with their Border, Image,
 * BoxShadow, ClipChildren, Opacity, transitions and picking. An outline of more than
 * BOX_POLYGON2D_MAX_EDGES edges is not drawn; a Rect, Circle or Line of the entity draws instead.
 *
 * @par A plaza on a map at 4 units per meter, with north (-Z) up:
 * @code
 * plaza_outline {
 *   Path2D: {start: {-6, -4}, closed: true, segments: [
 *     {kind: Line, end: {6, -4}},
 *     {kind: CatmullRom, end: {7, 3}},
 *     {kind: CatmullRom, end: {0, 6}},
 *     {kind: Line, end: {-6, 3}}
 *   ]}
 * }
 * map_plaza {
 *   Polygon2D: {path: plaza_outline, scale: {4, -4}}
 *   Rgb: {200, 190, 160}
 *   Border: {width: 1.5, color: {90, 80, 60, 255}}
 * }
 * @endcode
 */
ECS_STRUCT(Polygon2D, {
    ecs_entity_t path; /**< Entity with a Path2D, a Profile2D or a Path3D */
    vec2 scale;        /**< Scale of the path x and y, default 1, 1 */
    vec2 offset;       /**< Offset added to the scaled points */
    float width;       /**< Width of the stroke of an open path, default 1 */
});

/** Most edges a Polygon2D draws with, its outline and holes together */
#define BOX_POLYGON2D_MAX_EDGES (4096)

/** Rounded corners and an inner border of the Rect, Circle or Polygon2D of the entity.
 *
 * The border lies inside the edge of the shape and the fill (the Rgb of the entity) inside the
 * border. The radius rounds the corners of a Rect and is clamped to half its smaller side.
 *
 * Transitionable: width and radius interpolate linearly, the color per channel in display
 * encoding, negative values draw as 0. Picking, layout and ClipChildren use the target values.
 */
ECS_STRUCT(Border, {
    float width;  /**< Width of the border, 0 for none */
    float radius; /**< Corner radius of a Rect */
    rgba color;   /**< Color of the border, default opaque black */
});

/** Soft shadow drawn behind the Rect, Circle or Polygon2D of the entity, like a CSS box-shadow.
 *
 * Lengths are in the units of the shape. The shadow is the outline moved by the offset and grown
 * by the spread, with a Gaussian edge of a standard deviation of half the blur.
 *
 * Its alpha is that of the color times the opacity of the entity. It is not drawn under the
 * shape, nor on a Line, a stroked Polygon2D or Text. Picking and layout ignore it.
 */
ECS_STRUCT(BoxShadow, {
    float offset_x; /**< Horizontal offset of the shadow */
    float offset_y; /**< Vertical offset of the shadow */
    float blur;     /**< Blur radius, twice the standard deviation of the edge, 0 for sharp */
    float spread;   /**< Growth of the shadow box on each side, negative to shrink it */
    rgba color;     /**< Color of the shadow, display encoded, default opaque black */
});

/** Area of a texture shown on the Rect, Circle or Polygon2D of the entity.
 *
 * The area is u0, v0 to u1, v1 in texture coordinates, with v 0 at the top of the image, over
 * the shape or the bounds of a Polygon2D outline; a constructed Image shows the whole texture.
 * The texture is multiplied with the Rgb of the entity, which defaults to white for an Image.
 */
ECS_STRUCT(Image, {
    ecs_entity_t texture; /**< Entity with a TexturePath, or the texture of a Surface */
    float u0;             /**< Left edge of the area */
    float v0;             /**< Top edge of the area */
    float u1;             /**< Right edge of the area, default 1 */
    float v1;             /**< Bottom edge of the area, default 1 */
});

/** How a part of an ImageSlice fills its area */
ECS_ENUM(SliceFill, {
    SliceStretch = 0, /**< The part stretches to its area */
    SliceTile = 1     /**< The part repeats at its own size from its start, cut at the far end */
});

/** Nine-slice scaling of the Image of a Rect, the CSS border-image model.
 *
 * The insets, in texels of the texture, cut the area of the Image into nine parts. Corners draw
 * at their size times scale, edges and center fill the rest, stretched or tiled. Corners that do
 * not fit scale down together, as in CSS. Until the texture size is known the plain Image draws.
 *
 * Rgb, Opacity, Border and ClipChildren apply as for a plain Image, TextureTransform does not,
 * and a Circle shows the plain Image. Picking onto a Surface texture maps the hit through the
 * same parts (box_image_slice_map).
 *
 * @par A wood panel from a 64 by 64 frame texture with 20 texel corners and a tiled center:
 * @code
 * template WoodPanel {
 *   prop w: f32 = 300
 *   prop h: f32 = 120
 *   Item: {width: {mode: Fixed, value: w}, height: {mode: Fixed, value: h}}
 *   Rect: {1, 1}
 *   Image: {texture: castle_ui_frame}
 *   ImageSlice: {left: 20, top: 20, right: 20, bottom: 20, edges: SliceTile,
 *     center: SliceTile}
 *   Border: {radius: 6}
 * }
 * @endcode
 */
ECS_STRUCT(ImageSlice, {
    float left;         /**< Inset of the left slices in texels of the texture, from the area */
    float top;          /**< Inset of the top slices */
    float right;        /**< Inset of the right slices */
    float bottom;       /**< Inset of the bottom slices */
    float scale;        /**< Logical pixels per texel of the corners and edges, default 1 */
    SliceFill edges;    /**< Fill of the four edges, default SliceStretch */
    SliceFill center;   /**< Fill of the center, default SliceStretch */
    bool hollow;        /**< The center is not drawn, default false */
});

/** The nine parts of a sliced Image on an element of a size (box_image_slice_resolve).
 *
 * The columns and rows are the edges of the parts in the units of the element from its top left
 * corner: x[0] is 0, x[1] the right edge of the left corners, x[2] the left edge of the right
 * corners and x[3] the width; u and v are the texture coordinates at those edges.
 */
typedef struct box_image_slice_t {
    float x[4];         /**< Column edges, 0 to the width */
    float y[4];         /**< Row edges, 0 to the height, down */
    float u[4];         /**< Texture u at the column edges */
    float v[4];         /**< Texture v at the row edges */
    float period[4];    /**< Length a tiled part repeats at, 0 for a stretched one: the top and
                         *   bottom edges along x, the left and right edges along y, the center
                         *   along x and along y */
    float scale;        /**< Units of the element per texel of the corners, after they fit */
    bool hollow;        /**< The center is not drawn */
} box_image_slice_t;

/** Resolve the nine parts of a sliced Image on an element.
 *
 * @param image The Image
 * @param slice The ImageSlice
 * @param texture_width Width of the texture in texels
 * @param texture_height Height of the texture in texels
 * @param width Width of the element
 * @param height Height of the element
 * @param out Receives the parts
 * @return Whether the image is sliced, false when the texture or the element or the area of
 * the image has no size, in which case out maps the element to the plain area
 */
bool box_image_slice_resolve(
    const Image *image,
    const ImageSlice *slice,
    float texture_width,
    float texture_height,
    float width,
    float height,
    box_image_slice_t *out);

/** Map a point of an element to the texture coordinate of its sliced Image, as the shader does.
 *
 * @param slice The resolved parts
 * @param x Distance of the point from the left of the element
 * @param y Distance of the point from the top of the element
 * @param uv Receives the texture coordinate
 * @return Whether the image is drawn there, false in the center of a hollow one
 */
bool box_image_slice_map(
    const box_image_slice_t *slice,
    float x,
    float y,
    float uv[2]);

/** Vertex of a shape mesh, laid out to be copied into a vertex buffer as is */
typedef struct box_vertex_t {
    vec3 position; /**< Position in unit shape space */
    vec3 normal;   /**< Unit length normal pointing out of the shape */
    vec2 uv;       /**< Texture coordinate in 0..1 */
} box_vertex_t;

/** CPU side triangle mesh of a shape, front faces are counter-clockwise */
typedef struct box_mesh_t {
    box_vertex_t *vertices;  /**< Vertex array */
    uint32_t *indices;       /**< Three indices per triangle */
    rgba *colors;            /**< One color per vertex, NULL when the mesh has none */
    vec4 *data;              /**< Two vec4 of data per vertex, data0 then data1 (channels 0 to
                              *   3 and 4 to 7), vertex_capacity pairs; NULL when the mesh has
                              *   none, which costs the renderer nothing */
    vec4 *data_upper;        /**< Two vec4 of data per vertex, data2 then data3 (channels 8
                              *   to 11 and 12 to 15), vertex_capacity pairs; NULL for zeros;
                              *   only with data */
    vec4 *surface_assets;    /**< Surface vectors of a Sweep, Loft, Lathe or extrusion, NULL
                              *   for none */
    int32_t surface_asset_count; /**< Number of vectors in surface_assets */
    int32_t vertex_count;    /**< Number of vertices */
    int32_t index_count;     /**< Number of indices */
    int32_t vertex_capacity; /**< Allocated vertices */
    int32_t index_capacity;  /**< Allocated indices */
    vec3 min;                /**< Minimum corner of the bounds */
    vec3 max;                /**< Maximum corner of the bounds */
} box_mesh_t;

/** Mesh parameters of a shape value, values with equal keys share one mesh.
 *
 * A shape with more parameters registers a larger key (box_shape_desc_t.key_size): a struct
 * that starts with a box_shape_key_t. Keys are compared byte for byte over their size.
 */
typedef struct box_shape_key_t {
    int32_t i[4]; /**< Topology parameters such as segments and smooth */
    float f[4];   /**< Proportions that a scale cannot express, quantized */
} box_shape_key_t;

/** Largest key size a shape can register */
#define BOX_SHAPE_KEY_SIZE_MAX (512)

/** What a callback of a registered shape is called for */
typedef struct box_shape_input_t {
    const ecs_world_t *world;          /**< The world */
    const void *value;                 /**< The shape component value; for generate the first
                                        *   value that produced the key */
    int32_t level;                     /**< Level of detail, 0 for the mesh of the value */
    const box_surface_data_t *surface; /**< Surface of the value at the level, NULL for a
                                        *   shape without surface and for scale */
    void *ctx;                         /**< Context of the registration */
} box_shape_input_t;

/** Compute the mesh key of a shape value at a level of detail; the key is zeroed over its size
 * before the call.
 *
 * Each level of a shape with levels of detail halves the segment counts of the level before it
 * down to the minimum of the shape; a value without detail to drop fills the key of the level
 * before.
 *
 * @param in The shape value, level, surface and context
 * @param key The key to fill
 */
typedef void (*box_shape_key_fn)(
    const box_shape_input_t *in,
    box_shape_key_t *key);

/** Generate the unit mesh of a key with box_mesh_vertex and box_mesh_triangle.
 *
 * @param in The first shape value that produced the key, its level, surface and context
 * @param key The key
 * @param mesh The empty mesh to fill
 */
typedef void (*box_shape_generate_fn)(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh);

/** Compute the instance scale that turns the unit mesh into the shape value.
 *
 * @param in The shape value and context
 * @param scale The scale to fill
 */
typedef void (*box_shape_scale_fn)(
    const box_shape_input_t *in,
    vec3 scale);

/** Fill the parametric surface and the local bounds of a shape value at a level of detail.
 * Called before the key, which reads the surface.
 *
 * @param in The shape value, level and context
 * @param data The surface parameters to fill
 * @param min The minimum corner of the bounds to fill
 * @param max The maximum corner of the bounds to fill
 */
typedef void (*box_shape_surface_fn)(
    const box_shape_input_t *in,
    box_surface_data_t *data,
    vec3 min,
    vec3 max);

/** Registration of a shape component */
typedef struct box_shape_desc_t {
    ecs_entity_t component;         /**< The shape component */
    box_shape_key_fn key;           /**< Key function, NULL when every value shares one mesh */
    box_shape_generate_fn generate; /**< Mesh generator */
    box_shape_scale_fn scale;       /**< Scale function, NULL for a scale of one */
    box_shape_surface_fn surface;   /**< Parametric surface function, NULL for none */
    void *ctx;                      /**< Context passed to the callbacks */
    bool lod;                       /**< Whether the key function computes levels of detail,
                                     *   else every level draws the mesh of the value */
    ecs_size_t key_size;            /**< Size of the key, a struct that starts with a
                                     *   box_shape_key_t, at most BOX_SHAPE_KEY_SIZE_MAX;
                                     *   0 for a box_shape_key_t */
    float lod_pixels;               /**< Projected size in pixels used to select a level of
                                     *   detail */
} box_shape_desc_t;

/** Register a shape so that setting its component selects a cached mesh.
 *
 * Register a shape before its component is used, as adding the shape also adds ShapeMesh.
 *
 * @param world The world, which must have imported box.geometry
 * @param desc The shape registration
 * @return Zero on success, nonzero when the registration is invalid, a duplicate or too late
 */
int box_shape_register(
    ecs_world_t *world,
    const box_shape_desc_t *desc);

/** Append a vertex to a mesh.
 *
 * @param mesh The mesh
 * @param position The position
 * @param normal The unit length normal
 * @param u The U texture coordinate
 * @param v The V texture coordinate
 * @return The index of the vertex
 */
int32_t box_mesh_vertex(
    box_mesh_t *mesh,
    const vec3 position,
    const vec3 normal,
    float u,
    float v);

/** Set the per vertex data of a vertex of a mesh (Mesh3.data0 and data1).
 *
 * The first call gives the mesh its data, zero for the vertices it does not set; a mesh
 * without data (no call) uploads no data stream. Shaders read it in the vertex stage, a
 * VertexReveal material hides the parts whose channel is below its threshold.
 *
 * A shape with levels of detail sets it at every level, as its levels draw with the pipelines
 * of its level 0.
 *
 * @param mesh The mesh
 * @param index The vertex, below vertex_count
 * @param data0 Channels 0 to 3
 * @param data1 Channels 4 to 7
 */
void box_mesh_vertex_data(
    box_mesh_t *mesh,
    int32_t index,
    const vec4 data0,
    const vec4 data1);

/** Set the upper per vertex data of a vertex of a mesh (Mesh3.data2 and data3), which a
 * WindSway with pivots reads for the ancestors of the branch of the vertex.
 *
 * Gives the mesh data, as box_mesh_vertex_data does, when it has none. The renderer uploads
 * the four vec4 of every vertex of a mesh with data, zero where the mesh has no upper data.
 *
 * @param mesh The mesh
 * @param index The vertex, below vertex_count
 * @param data2 Channels 8 to 11
 * @param data3 Channels 12 to 15
 */
void box_mesh_vertex_data_upper(
    box_mesh_t *mesh,
    int32_t index,
    const vec4 data2,
    const vec4 data3);

/** Append a triangle, wound counter-clockwise around the normals of its vertices.
 *
 * @param mesh The mesh
 * @param a First vertex index
 * @param b Second vertex index
 * @param c Third vertex index
 */
void box_mesh_triangle(
    box_mesh_t *mesh,
    int32_t a,
    int32_t b,
    int32_t c);

/** Round a proportion so that values that look the same share a mesh key.
 *
 * @param value The proportion
 * @return The value rounded to a multiple of 1/4096
 */
float box_shape_quantize(
    float value);

/** Get the opening of an Arch as it is drawn. An ArchPanel of the width and height of the
 * opening, with the style and segments of the Arch, at its position fills it.
 *
 * @param arch The Arch
 * @param out Receives the opening, not valid for an Arch without an opening
 * @return Whether the Arch has an opening
 */
bool box_arch_opening(
    const Arch *arch,
    ArchOpening *out);

/** Get the length of the faces of an Arch inside its block, around the opening: the jambs, the
 * curve over them and the sill when it has one, which closes the loop.
 *
 * @param arch The Arch
 * @param scale Scale of the Arch on top of its size
 * @param loop Receives whether the faces close a loop, false without an opening
 * @return The length, 0 for an Arch without an opening
 */
float box_arch_inner_length(
    const Arch *arch,
    const vec3 scale,
    bool *loop);

/** Get the length of the edge of an ArchPanel: its sides and the curve over its slice.
 *
 * @param panel The ArchPanel
 * @param scale Scale of the ArchPanel on top of its size
 * @return The length
 */
float box_arch_panel_edge_length(
    const ArchPanel *panel,
    const vec3 scale);

/** A point of a plan in the XZ plane of its entity. A list of them in a member of a component
 * or in a template prop, such as prop footprint: PlanPoint[] = [{-3, 3}, {3, 3}, {3, -7}],
 * is a list of points the editor gives handles to drag, insert and remove. In script {x, z}.
 */
ECS_STRUCT(PlanPoint, {
    float x;             /**< X in the space of the entity */
    float z;             /**< Z in the space of the entity */
});

/** Form of a Roof */
ECS_ENUM(RoofForm, {
    RoofHip,      /**< Every edge is an eave */
    RoofGable,    /**< The edges within 45 degrees of ridge_edge are eaves, the others gables */
    RoofHalfHip,  /**< A gable whose gables are hipped at the top, by half_hip */
    RoofShed      /**< ridge_edge is the only eave, the other edges are gables */
});

/** Wall shell built around a footprint in the XZ plane */
ECS_STRUCT(Shell, {
    ecs_vec(PlanPoint) footprint; /**< Outline of the walls */
    bool round;                   /**< Build a round shell */
    int32_t segments;             /**< Number of sides of a round shell */
    float height;                 /**< Height at the eaves */
    float thickness;              /**< Wall thickness */
    ecs_entity_t roof;            /**< Roof whose underside the walls follow */
});

/** Pattern covering a wall */
ECS_ENUM(CoursesPattern, {
    CoursesAshlar,      /**< Regular courses of dressed stone */
    CoursesRubble,      /**< Irregular stonework */
    CoursesBrick,       /**< Rows of bricks */
    CoursesTimber,      /**< Timber framing with infill */
    CoursesPlanks,      /**< Wooden boards */
    CoursesLattice      /**< Crossing strips of latticework */
});

/** Surface treatment of a wall in courses */
ECS_STRUCT(Courses, {
    CoursesPattern pattern; /**< Layout of the courses */
    rgb stone;              /**< Color of the masonry */
    rgb infill;             /**< Color between timbers or masonry blocks */
    rgb frame;              /**< Color of the frame */
    rgb accent;             /**< Color used for accents */
    float height;           /**< Height of each course */
    float length;           /**< Nominal length of a block */
    float jitter;           /**< Random variation in block dimensions */
    float relief;           /**< Depth of the raised faces */
    float bevel;            /**< Bevel size at the edges */
    float joint;            /**< Width of the joints */
    float shade;            /**< Variation in shading between blocks */
    float keep;             /**< Fraction of blocks to retain, 0 for all */
    float spacing;          /**< Spacing of frame members */
    float brace;            /**< Fraction of each floor height covered by diagonal braces */
    float floors;           /**< Number of floors in the frame */
    float margin;           /**< Margin around the panel */
    int32_t seed;           /**< Seed for the pattern */
});

/** Arrangement of overlapping roof tiles */
ECS_ENUM(TilesPattern, {
    TilesShingle,       /**< Rows of shingles */
    TilesSlate          /**< Rows of slate tiles */
});

/** Tiles laid over the faces of a roof */
ECS_STRUCT(Tiles, {
    TilesPattern pattern; /**< Layout of the tiles */
    rgb color;            /**< Main tile color */
    rgb accent;           /**< Color of accent tiles */
    vec2 size;            /**< Width and height of a tile */
    float jitter;         /**< Random variation in the layout */
    float lift;           /**< Height of the raised edge */
    float gap;            /**< Space between tiles */
    float shade;          /**< Variation in shading between tiles */
    float accent_chance;  /**< Probability of choosing the accent color */
    float base_shade;     /**< Shading of the surface under the tiles */
    int32_t seed;         /**< Seed for the layout */
});

/** A procedural crown of leaves with an optional trunk */
ECS_STRUCT(Foliage, {
    float radius;        /**< Radius of the crown */
    float trunk;         /**< Height of the trunk */
    float trunk_radius;  /**< Radius of the trunk */
    int32_t lobes;       /**< Number of clusters in the crown */
    float density;       /**< Density of the leaves */
    vec2 leaf;           /**< Dimensions of a leaf */
    float accent_chance; /**< Probability of an accent leaf */
    rgb leaves;          /**< Main leaf color */
    rgb accent;          /**< Color of accent leaves */
    rgb wood;            /**< Color of the trunk */
    int32_t seed;        /**< Seed for the shape and colors */
});

/** A faceted rock with an irregular outline */
ECS_STRUCT(Rock, {
    float radius;       /**< Horizontal radius */
    float height;       /**< Height above the origin */
    int32_t sides;      /**< Number of sides around the perimeter */
    float drop;         /**< Depth below the base as a fraction of height */
    rgb color;          /**< Color of the faces */
    int32_t seed;       /**< Seed for the outline */
});

/** Hanging sheet of cloth with a shaped hem */
ECS_STRUCT(Cloth, {
    float width;        /**< Width of the sheet */
    float height;       /**< Length of the sides */
    float point;        /**< Extra length at the center of the hem */
    float fold;         /**< Depth of the fold across the sheet */
    int32_t columns;    /**< Subdivisions across the width */
    int32_t rows;       /**< Subdivisions down the length */
    float wave;         /**< Amplitude of the waves in the cloth */
    int32_t seed;       /**< Seed for the wave phase */
    bool wind;          /**< Generate vertex data for wind animation */
});

/** Fit a vertical shape to the surface below it */
ECS_STRUCT(Plumb, {
    ecs_entity_t types[4]; /**< Additional types of surfaces to check */
    bool move;             /**< Move the shape onto the surface instead of extending its base */
});

/** Roof over a convex footprint in the XZ plane, its underside on the footprint at y 0. Every
 * eave edge rises inward at pitch, so the faces follow the straight skeleton of the footprint;
 * a gable edge rises vertically and leaves a gable end for a wall to fill, see box_roof_edge.
 *
 * Mesh and UVs are in the units of the footprint: u along the eave and v down the slope, the
 * top of a texture toward the ridge. MappingUv with a TextureTransform scale of one over a size,
 * or MappingObject with that size, repeats the texture every size units on every face.
 */
ECS_STRUCT(Roof, {
    ecs_vec(PlanPoint) footprint; /**< Convex outline in the XZ plane */
    bool round;                   /**< Use a round footprint */
    int32_t segments;             /**< Number of sides of a round footprint */
    RoofForm form;                /**< Arrangement of the slopes and gables */
    float pitch;                  /**< Slope angle in radians */
    int32_t ridge_edge;           /**< Footprint edge defining the ridge direction */
    float overhang;               /**< Distance the eaves project beyond the walls */
    float thickness;              /**< Thickness of the roof */
    float sag;                    /**< Amount the roof dips between supports */
    float half_hip;               /**< Fraction of a gable covered by a half hip */
    bool level_eaves;             /**< Keep the eaves level when applying sag */
    float flare;                  /**< Flare of the lower part of the slope */
    int32_t columns;              /**< Subdivisions along the eaves */
});

/** The underside of a Roof over an edge of its footprint, the result of box_roof_edge and the
 * script function box.geometry.roof_edge(e, edge).
 *
 * Heights are above the footprint and distances along the edge from its first corner; for an
 * eave they are all 0. The script function box.geometry.roof_height(e, x, z) returns
 * box_roof_height.
 */
ECS_STRUCT(RoofEdge, {
    bool gable;      /**< The edge has a gable end, the roof rises vertically above it */
    float length;    /**< Length of the edge */
    float start;     /**< Height of the roof over the first corner */
    float end;       /**< Height of the roof over the second corner */
    float peak;      /**< Highest point of the roof over the edge */
    float peak_from; /**< Distance where the peak starts */
    float peak_to;   /**< Distance where the peak ends, past peak_from when a half hip cuts it */
});

/** What holds a point that the editor edits */
ECS_ENUM(EditPointKind, {
    EditPointPlan,       /**< An element of a list of PlanPoint */
    EditPointPath2D,     /**< A point of a Path2D: the start or the end of a segment */
    EditPointPath3D      /**< A point of a Path3D: the start or the end of a segment */
});

/** A point of an entity that the editor edits, see box.geometry.edit_points */
ECS_STRUCT(EditPoint, {
    ecs_entity_t component; /**< Component or template that holds the point */
    char *list;          /**< Member path of the list of PlanPoint, empty for a path */
    char *member;        /**< Member path of the point, such as footprint[2] or segments[0].end */
    int32_t index;       /**< Index of the point in its list */
    int32_t count;       /**< Points of its list */
    EditPointKind kind;  /**< What holds the point */
    vec3 point;          /**< The point in the space of the entity */
    bool closed;         /**< The list loops back to its first point */
});

/** A change of a list of points, see box.geometry.edit_points_insert */
ECS_STRUCT(EditPointsChange, {
    char *member;        /**< Member path to set, empty for the whole value, NULL for no change */
    char *value;         /**< The value to set as script text, empty for no change */
});

/** Arc length table of a Path3D or a Path2D, to sample the path by the distance along it.
 *
 * A Path2D has its points at (x, y, 0). Distances run from 0 at the start to total at the end,
 * through the closing segment of a closed path.
 */
typedef struct box_path_arc_t {
    bool valid;          /**< The path is valid, otherwise the rest is empty */
    bool closed;         /**< The path loops back to its start */
    int32_t count;       /**< Segments, including the closing segment of a closed path */
    int32_t samples;     /**< Entries of lengths and params */
    vec3 (*cubics)[4];   /**< Cubic Bezier points of every segment */
    float *lengths;      /**< Arc length at every sample, from 0 to total */
    float *params;       /**< Segment index plus segment parameter at every sample */
    float *anchors;      /**< Distance of every point, count + 1 of them, the start first */
    float total;         /**< Length of the path */
} box_path_arc_t;

/** Build the arc length table of a Path3D.
 *
 * @param path The path, may be NULL
 * @param out Receives the table, invalid when the path is; free it with box_path_arc_fini
 * @return Whether the path is valid
 */
bool box_path_arc_init3(
    const Path3D *path,
    box_path_arc_t *out);

/** Build the arc length table of a Path2D, its points at (x, y, 0).
 *
 * @param path The path, may be NULL
 * @param out Receives the table, invalid when the path is; free it with box_path_arc_fini
 * @return Whether the path is valid
 */
bool box_path_arc_init2(
    const Path2D *path,
    box_path_arc_t *out);

/** Free the arrays of an arc length table.
 *
 * @param arc The table
 */
void box_path_arc_fini(
    box_path_arc_t *arc);

/** Get the arc length table of the path of an entity: its Path3D, else its Path2D, owned or
 * inherited. The table is built when first asked for and kept until the path changes, shared
 * by the instances of the prefab that owns the path.
 *
 * @param world The world
 * @param entity The entity with the path
 * @return The table, NULL when the entity has no path; it is invalid when the path is
 */
const box_path_arc_t* box_path_arc_get(
    const ecs_world_t *world,
    ecs_entity_t entity);

/** Evaluate a path at a distance along it.
 *
 * @param arc The table of a valid path
 * @param distance The distance, clamped to 0 to the length, wrapped for a closed path
 * @param point Receives the point, may be NULL
 * @param tangent Receives the unit tangent, may be NULL
 */
void box_path_arc_eval(
    const box_path_arc_t *arc,
    float distance,
    vec3 point,
    vec3 tangent);

/** Find the point of a path closest to a point.
 *
 * @param arc The table of a valid path
 * @param p The point
 * @param point Receives the closest point of the path, may be NULL
 * @return The distance along the path of the closest point
 */
float box_path_arc_closest(
    const box_path_arc_t *arc,
    const vec3 p,
    vec3 point);

/** Get the underside of a Roof over an edge of its footprint, a gable end to fill when gable
 * is true.
 *
 * Over a footprint of up to four corners the roof is linear from start to the peak and from the
 * peak to end; over a larger one it can pass above those lines.
 *
 * @param roof The Roof
 * @param edge Index of the edge, from corner edge to the next
 * @param out Receives the edge, zeroed for an invalid roof or edge
 * @return Whether the roof and the edge are valid
 */
bool box_roof_edge(
    const Roof *roof,
    int32_t edge,
    RoofEdge *out);

/** Get the height of the underside of a Roof, with its sag, above a point of the plane of its
 * footprint.
 *
 * @param roof The Roof
 * @param x X of the point
 * @param z Z of the point
 * @return The height, 0 for an invalid roof
 */
float box_roof_height(
    const Roof *roof,
    float x,
    float z);

/** Get why the footprint of a Roof cannot be resolved.
 *
 * @param roof The Roof
 * @return The reason, NULL when it is valid
 */
const char* box_roof_footprint_error(
    const Roof *roof);

/** Register the box.geometry module.
 *
 * In Path3D or Path2D space, use path_length(e), path_point(e, distance) and path_tangent(e,
 * distance). path_closest(e, point) returns the nearest distance along the path, path_points(e)
 * the point count and path_anchor(e, index) a point's distance.
 *
 * edit_points(e, xz) lists Path3D, Path2D (XZ if xz, else XY) and PlanPoint lists.
 * edit_points_insert(e, component, list, index) and edit_points_remove(e, component, list, index)
 * return edits to insert at the preceding edge midpoint or remove the point.
 *
 * @param world The world
 */
void BoxGeometryImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
