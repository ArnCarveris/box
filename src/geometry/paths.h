/**
 * @file geometry/paths.h
 * @brief Sampling and evaluation of 2D and 3D path components.
 */

#ifndef BOX_GEOMETRY_PATHS_H
#define BOX_GEOMETRY_PATHS_H

#include "mesh_cache.h"

#define BOX_PATH_STEPS 16
#define BOX_PATH_MAX_STEPS 64

bool box_path2_sample(const ecs_world_t *world, ecs_entity_t entity, ecs_vec_t *points);
bool box_path3_sample(const ecs_world_t *world, ecs_entity_t entity, ecs_vec_t *points);
bool box_path2_sample_steps(const ecs_world_t *world, ecs_entity_t entity, int steps,
    ecs_vec_t *points);
bool box_path3_sample_steps(const ecs_world_t *world, ecs_entity_t entity, int steps,
    ecs_vec_t *points);
int box_path_steps(int32_t value);
bool box_path2_evaluate(const Path2D *path, float t, vec2 point);
bool box_path3_evaluate(const Path3D *path, float t, vec3 point);

/* Whether a path has at least one segment, known segment kinds and finite points. */
bool box_path2_valid(const Path2D *path);
bool box_path3_valid(const Path3D *path);

/* The segments of a valid path, including the closing segment that a closed path whose last
 * segment does not end at the start gets. The closing segment is Catmull-Rom when the last
 * segment is, otherwise a line. */
int box_path2_count(const Path2D *path);
int box_path3_count(const Path3D *path);

/* Resolve segment index, 0 to the count - 1, of a valid path to the four points of its cubic
 * Bezier and return its kind. Evaluation, sampling and surface packing all go through this. A
 * Catmull-Rom segment takes its neighbours from the adjacent anchors, the endpoint itself at the
 * ends of an open path and wrapping around a closed one. A 2D path leaves z at 0. */
PathSegmentKind box_path2_cubic(const Path2D *path, int index, vec3 out[4]);
PathSegmentKind box_path3_cubic(const Path3D *path, int index, vec3 out[4]);
void box_geometry_paths_init(ecs_world_t *world);

/** Register the arc length cache of Path3D and Path2D and the path script functions.
 *
 * @param world The world
 */
void box_geometry_path_arc_init(
    ecs_world_t *world);

/** Register PlanPoint, the edit point types and the script functions that list, insert and
 * remove the points an editor edits.
 *
 * @param world The world
 */
void box_geometry_edit_points_init(
    ecs_world_t *world);

/** Test whether all values in an array are finite.
 *
 * @param values The values
 * @param count Number of values
 * @return True if every value is finite
 */
bool box_path_finite(
    const float *values,
    int count);

/** Twice the signed area of a closed 2D polygon, positive when counter-clockwise.
 *
 * @param points The x and y of each point
 * @param count Number of points
 * @return Twice the signed area
 */
double box_path_signed_area(
    const float *points,
    int32_t count);

/** Test whether a list of points holds more than one distinct position.
 *
 * @param points The points
 * @param count Number of points
 * @param stride Floats from one point to the next
 * @param dimensions Coordinates compared per point
 * @return True when a point differs from the first
 */
bool box_path_spans(
    const float *points,
    int32_t count,
    int32_t stride,
    int32_t dimensions);

/** Check that an entity holds a usable 2D or 3D path: it has the path component, the path is
 * valid, closed or open as required and spans more than one point, and a closed 2D path has
 * three points and an area.
 *
 * Without a points vector the span is that of the control points, and the point count and
 * area are not checked.
 *
 * @param world The world
 * @param entity The path entity
 * @param three True to check Path3D, false to check Path2D
 * @param closed 1 if the path must be closed, 0 if it must be open, -1 if either
 * @param steps Steps of each curve segment, 0 for the default
 * @param points Receives the samples of the path, vec2 or vec3, or NULL to not sample
 * @return NULL if the path is usable, otherwise the reason it is not
 */
const char* box_path_check(
    const ecs_world_t *world,
    ecs_entity_t entity,
    bool three,
    int32_t closed,
    int steps,
    ecs_vec_t *points);

/** Test whether segments ab and cd intersect, ignoring segments that share an endpoint.
 *
 * @param a Start of the first segment
 * @param b End of the first segment
 * @param c Start of the second segment
 * @param d End of the second segment
 * @return True if the segments intersect and share no endpoint
 */
bool box_intersects(
    const float *a,
    const float *b,
    const float *c,
    const float *d);

/** Even-odd point in polygon test over profile points linked by their next index (w).
 *
 * @param points The profile points
 * @param count Number of points
 * @param x The x coordinate of the test point
 * @param z The z coordinate of the test point
 * @return True if the point is inside
 */
bool box_polygon_contains(
    const vec4 *points,
    int count,
    float x,
    float z);

/** Triangulate a profile by bridging holes into the outer ring and ear clipping.
 *
 * @param points The profile points, outer ring first followed by hole rings
 * @param count Number of points
 * @param outer Number of points in the outer ring
 * @param triangles Output vector of int triangle indices, cleared on failure
 * @return True if triangulation succeeded
 */
bool box_triangulate(
    const vec4 *points,
    int count,
    int outer,
    ecs_vec_t *triangles);

/** Check that a Sweep, Loft, Lathe or ProfileExtrusion resolves to a surface. A value that
 * refers to a path or profile that is deleted, or to a profile whose outer path or hole is
 * deleted, has no surface without being invalid: deleting an asset leaves its users empty.
 *
 * @param world The world
 * @param component The component of the value
 * @param value The value
 * @return NULL when the value resolves or uses a deleted asset, otherwise the reason it does
 * not resolve
 */
const char* box_asset_shape_error(
    const ecs_world_t *world,
    ecs_entity_t component,
    const void *value);

#endif
