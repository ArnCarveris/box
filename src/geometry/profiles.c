/**
 * @file geometry/profiles.c
 * @brief Surface asset packing, triangulation, and mesh generation for profile shapes.
 *
 * Covers Sweep, Loft, Lathe, and ProfileExtrusion, and re-triggers them when their paths change.
 */

#include "paths.h"
#include "mesh_gen.h"
#include <limits.h>
#include <stddef.h>
#include <math.h>

/** Append a finite vec4 to a surface asset buffer.
 *
 * @param data The asset buffer (vector of vec4)
 * @param value The value to append
 * @return False if the value is not finite or the asset capacity is exceeded
 */
static bool box_asset_append(
    ecs_vec_t *data,
    const vec4 value)
{
    bool result = true;
    for (int i = 0; result && i < 4; i ++) {
        result = isfinite(value[i]);
    }

    if (result && (ecs_vec_count(data) >= INT_MAX / (int)sizeof(vec4) ||
        ecs_vec_count(data) >= (1 << 24) - 24))
    {
        ecs_err("surface asset capacity exceeded");
        result = false;
    }

    if (result) {
        glm_vec4_copy(ECS_CONST_CAST(float*, value), *ecs_vec_append_t(NULL, data, vec4));
    }

    return result;
}

/** Direction of a cubic at its start or end, from the nearest distinct control point.
 *
 * @param cubic The four points of the cubic
 * @param end Whether to take the direction at the end
 * @param out Receives the unit direction, zero for a degenerate cubic
 */
static void box_path2_tangent(
    vec3 cubic[4],
    bool end,
    vec2 out)
{
    out[0] = out[1] = 0;
    bool found = false;
    for (int i = 1; i < 4 && !found; i ++) {
        const float *a = end ? cubic[3 - i] : cubic[0];
        const float *b = end ? cubic[3] : cubic[i];
        float x = b[0] - a[0], y = b[1] - a[1], length = hypotf(x, y);
        if (length > 1e-6f) {
            out[0] = x / length;
            out[1] = y / length;
            found = true;
        }
    }
}

/** Cosine of the angle between the tangents of two curves above which their anchor is smooth */
#define BOX_PATH_TANGENT 0.9998477f

/** Flag the samples of a closed Path2D that are corner anchors: between a Line and a curve
 * segment, or between two curve segments whose tangents do not line up.
 *
 * @param path The path, sampled by box_path2_sample_steps
 * @param steps Steps of each curve segment of the samples
 * @param count Number of samples of the path
 * @param flags Receives 1 for each corner sample, 0 otherwise
 */
static void box_path2_corners(
    const Path2D *path,
    int steps,
    int count,
    int *flags)
{
    int total = box_path2_count(path), index = 0;
    vec3 cubic[4];
    vec2 in, out;
    ecs_os_memset_n(flags, 0, int, count);
    PathSegmentKind previous = box_path2_cubic(path, total - 1, cubic);
    box_path2_tangent(cubic, true, in);
    for (int i = 0; i < total && index < count; i ++) {
        PathSegmentKind kind = box_path2_cubic(path, i, cubic);
        box_path2_tangent(cubic, false, out);
        if ((kind == PathLine) != (previous == PathLine) || (kind != PathLine &&
            previous != PathLine && glm_vec2_dot(in, out) < BOX_PATH_TANGENT))
        {
            flags[index] = 1;
        }

        box_path2_tangent(cubic, true, in);

        index += kind == PathLine ? 1 : steps;
        previous = kind;
    }
}

/** Reason a resolve fails when a surface asset is not finite or the asset buffer is full */
#define BOX_ASSET_FAILED "surface assets are not finite or exceed capacity"

/** Sample the outer path and holes of a Profile2D, or an open contour Path2D, into profile
 * points: x and y, the ring (0 for the outer path) and the index of the next point. The outer
 * path runs counter-clockwise and the holes clockwise.
 *
 * @param world The world
 * @param entity The Profile2D entity, 0 for a contour
 * @param contour The contour Path2D entity, 0 for a profile
 * @param steps Steps of each curve segment, 0 for the default
 * @param data Receives the profile points
 * @param outer Receives the number of points of the outer path
 * @param corners Receives the corner flag of each point, NULL to skip
 * @return NULL when the profile resolves, otherwise the reason it does not
 */
static const char* box_profile_resolve(
    const ecs_world_t *world,
    ecs_entity_t entity,
    ecs_entity_t contour,
    int steps,
    ecs_vec_t *data,
    int *outer,
    ecs_vec_t *corners)
{
    const char *reason = NULL;
    ecs_vec_t samples;
    int *flags = NULL;
    ecs_vec_init_t(NULL, &samples, vec2, 0);
    steps = box_path_steps(steps);
    const Profile2D *profile = entity && ecs_is_alive(world, entity) ?
        ecs_get(world, entity, Profile2D) : NULL;
    if (entity && contour) {
        reason = "set exactly one of profile or contour";
        goto done;
    }

    if (!profile && !contour) {
        reason = "missing Profile2D with a closed outer Path2D";
        goto done;
    }

    int holes = profile ? ecs_vec_count(&profile->holes) : 0;
    const ecs_entity_t *hole = profile ? ecs_vec_first(&profile->holes) : NULL;
    for (int ring = 0; !reason && ring <= holes; ring ++) {
        ecs_entity_t path_entity = ring ? hole[ring - 1] : (profile ? profile->outer : contour);
        ecs_vec_clear(&samples);
        reason = box_path_check(world, path_entity, false, profile != NULL, steps, &samples);
        if (reason) {
            goto done;
        }

        int count = ecs_vec_count(&samples), first = ecs_vec_count(data);
        const vec2 *points = ecs_vec_first(&samples);
        double area = box_path_signed_area((const float*)points, count);
        bool reverse = profile && ((area > 0) != (ring == 0));
        if (corners) {
            ecs_os_free(flags);
            flags = ecs_os_calloc_n(int, count);
            if (profile) {
                box_path2_corners(ecs_get(world, path_entity, Path2D), steps, count, flags);
            }
        }

        for (int i = 0; !reason && i < count; i ++) {
            int index = reverse ? count - 1 - i : i;
            int next = i + 1 == count ? (profile ? first : first + i) : first + i + 1;
            if (!box_asset_append(data, (vec4){points[index][0], points[index][1], ring, next})) {
                reason = BOX_ASSET_FAILED;
            } else if (corners) {
                *ecs_vec_append_t(NULL, corners, int) = flags[index];
            }
        }

        if (!ring) {
            *outer = count;
        }
    }
done:
    ecs_os_free(flags);
    ecs_vec_fini_t(NULL, &samples, vec2);

    return reason;
}

/** Normal of the side wall over the profile edge from a to b, in the XZ plane.
 *
 * @param a The start point of the edge
 * @param b The end point of the edge
 * @param out Receives the unit normal, zero for an edge of zero length
 */
static void box_profile_edge_normal(
    const float *a,
    const float *b,
    vec2 out)
{
    out[0] = b[1] - a[1];
    out[1] = a[0] - b[0];
    float length = hypotf(out[0], out[1]);
    if (length > 0) {
        out[0] /= length;
        out[1] /= length;
    } else {
        out[0] = out[1] = 0;
    }
}

/** Cosine of the crease angle, 30 degrees, above which a smooth extrusion keeps a corner */
#define BOX_PROFILE_CREASE 0.8660254f

/** Append the smooth side normals of a profile, one vector per point.
 *
 * Each vector holds the normal for the edge that ends at the point in xy and for the edge that
 * starts at it in zw: one blended normal where the profile is smooth, the edge normals at a
 * flagged corner or where the outline turns by more than the crease angle.
 *
 * @param points The profile points, as box_profile_resolve() packs them
 * @param corners The corner flag of each point
 * @param count Number of points
 * @param data The asset buffer to append to
 * @return False if the asset capacity is exceeded
 */
static bool box_profile_normals(
    const vec4 *points,
    const int *corners,
    int count,
    ecs_vec_t *data)
{
    int *previous = ecs_os_malloc_n(int, count);
    bool result = previous != NULL;
    for (int i = 0; result && i < count; i ++) {
        previous[i] = i;
    }

    for (int i = 0; result && i < count; i ++) {
        int next = (int)points[i][3];
        if (next >= 0 && next < count && next != i) {
            previous[next] = i;
        }
    }

    for (int i = 0; result && i < count; i ++) {
        vec2 in, out;
        box_profile_edge_normal(points[previous[i]], points[i], in);
        box_profile_edge_normal(points[i], points[(int)points[i][3]], out);
        if (in[0] == 0 && in[1] == 0) {
            glm_vec2_copy(out, in);
        } else if (out[0] == 0 && out[1] == 0) {
            glm_vec2_copy(in, out);
        }

        if (!corners[i] && glm_vec2_dot(in, out) >= BOX_PROFILE_CREASE) {
            vec2 n = {in[0] + out[0], in[1] + out[1]};
            glm_vec2_normalize(n);
            glm_vec2_copy(n, in);
            glm_vec2_copy(n, out);
        }

        result = box_asset_append(data, (vec4){in[0], in[1], out[0], out[1]});
    }

    ecs_os_free(previous);

    return result;
}

/** Pack the cubic segments of a path into a surface asset buffer, four points per segment.
 *
 * @param world The world
 * @param entity The path entity
 * @param three True for a Path3D, false for a Path2D
 * @param data The asset buffer
 * @param offset Receives the index of the first packed vector in the surface
 * @param count Receives the number of segments
 * @return NULL when the path is packed, otherwise the reason it is not
 */
static const char* box_path_pack(
    const ecs_world_t *world,
    ecs_entity_t entity,
    bool three,
    ecs_vec_t *data,
    int *offset,
    int *count)
{
    const char *reason = box_path_check(world, entity, three, -1, 0, NULL);
    if (reason) {
        goto done;
    }

    const Path2D *p2 = three ? NULL : ecs_get(world, entity, Path2D);
    const Path3D *p3 = three ? ecs_get(world, entity, Path3D) : NULL;
    *offset = 24 + ecs_vec_count(data);
    *count = three ? box_path3_count(p3) : box_path2_count(p2);
    for (int i = 0; !reason && i < *count; i ++) {
        vec3 cubic[4];
        if (three) {
            box_path3_cubic(p3, i, cubic);
        } else {
            box_path2_cubic(p2, i, cubic);
        }

        for (int k = 0; !reason && k < 4; k ++) {
            if (!box_asset_append(data, (vec4){cubic[k][0], cubic[k][1], cubic[k][2], 0})) {
                reason = BOX_ASSET_FAILED;
            }
        }
    }
done:
    return reason;
}

/** Pack the profile path and the inner path of a Lathe and compute its bounds.
 *
 * @param world The world
 * @param s The Lathe
 * @param data The asset buffer
 * @param d The surface to fill
 * @param min The minimum corner of the bounds to fill
 * @param max The maximum corner of the bounds to fill
 * @return NULL when the paths resolve, otherwise the reason they do not
 */
static const char* box_resolve_lathe(
    const ecs_world_t *world,
    const Lathe *s,
    ecs_vec_t *data,
    box_surface_data_t *d,
    vec3 min,
    vec3 max)
{
    int offset = 0, segments = 0;
    const char *reason = box_path_pack(world, s->profile, false, data, &offset, &segments);
    if (reason) {
        goto done;
    }

    d->p[4][0] = offset;
    d->p[4][1] = segments;
    if (s->inner) {
        reason = box_path_pack(world, s->inner, false, data, &offset, &segments);
        if (reason) {
            goto done;
        }

        d->p[4][2] = offset;
        d->p[4][3] = segments;
        d->p[1][0] = 1;
    }

    const vec4 *points = ecs_vec_first(data);
    for (int i = 0; i < ecs_vec_count(data); i ++) {
        float r = fabsf(points[i][0]);
        min[0] = min[2] = fminf(min[0], -r);
        max[0] = max[2] = fmaxf(max[0], r);
        min[1] = fminf(min[1], points[i][1]);
        max[1] = fmaxf(max[1], points[i][1]);
    }
done:
    return reason;
}

/** Pack the path of a Sweep with its frames and length table.
 *
 * @param world The world
 * @param s The Sweep
 * @param data The asset buffer
 * @param d The surface to fill
 * @return NULL when the path resolves, otherwise the reason it does not
 */
static const char* box_resolve_sweep(
    const ecs_world_t *world,
    const Sweep *s,
    ecs_vec_t *data,
    box_surface_data_t *d)
{
    const char *reason = NULL;
    vec4 *frames = NULL;
    int offset = 0, segments = 0;
    if (!s->profile == !s->contour) {
        reason = "set exactly one of profile or contour";
        goto done;
    }

    if (!box_path_finite(s->scale, 2) || !isfinite(s->taper) || !isfinite(s->roll)) {
        reason = "scale, taper, and roll must be finite";
        goto done;
    }

    reason = box_path_pack(world, s->path, true, data, &offset, &segments);
    if (reason) {
        goto done;
    }

    d->p[4][0] = offset;
    d->p[4][1] = segments;
    d->p[1][1] = s->taper;
    d->p[1][2] = s->roll;
    d->p[2][0] = s->scale[0];
    d->p[2][1] = s->scale[1];
    d->p[4][3] = s->contour ? 0 : 1;
    int64_t steps = (int64_t)segments * 32;
    if (steps + 1 <= (1 << 24) - 24 - ecs_vec_count(data) &&
        steps + 1 <= INT_MAX / (int)sizeof(vec4))
    {
        frames = ecs_os_malloc_n(vec4, steps + 1);
    }

    if (!frames) {
        reason = BOX_ASSET_FAILED;
        goto done;
    }

    d->assets = ecs_vec_first(data);
    box_surface_build_frames(d, frames, (int)steps);
    box_surface_build_lengths(d, frames, (int)steps, &d->p[9][2]);
    d->assets = NULL;
    d->p[8][0] = 24 + ecs_vec_count(data);
    d->p[8][1] = (float)steps;
    for (int i = 0; !reason && i <= steps; i ++) {
        if (!box_asset_append(data, frames[i])) {
            reason = BOX_ASSET_FAILED;
        }
    }

    const PathPoints *points = ecs_get(world, s->path, PathPoints);
    if (points && s->section != SectionUniform && ecs_vec_count(&points->points)) {
        const box_path_arc_t *arc = box_path_arc_get(world, s->path);
        if (arc && arc->valid && arc->count == segments) {
            d->p[8][2] = 24 + ecs_vec_count(data);
            PcgSection base = box_pcg_section((ecs_world_t*)world, s->path, 0);
            for (int i = 0; i <= segments; i ++) {
                PcgSection v = box_pcg_section((ecs_world_t*)world, s->path, arc->anchors[i]);
                bool offset_section = s->section == SectionOffset;
                float width = v.width > 0 ? v.width : s->scale[0];
                float height = v.height > 0 ? v.height : s->scale[1];
                vec4 scale = {offset_section ? s->scale[0] + width - base.width : width,
                    offset_section ? s->scale[1] : height, offset_section ? -v.height : 0, 0};
                if (!box_asset_append(data, scale)) {
                    reason = BOX_ASSET_FAILED;
                    break;
                }
            }
        }
    }
done:
    ecs_os_free(frames);

    return reason;
}

/** Place the profile of each section of a Loft and compute its bounds.
 *
 * @param world The world
 * @param loft The Loft
 * @param steps Steps of each curve segment of the profiles
 * @param profile The resolved profile of the first section
 * @param outer Number of points of the outer path of the first section
 * @param data The asset buffer
 * @param d The surface to fill
 * @param min The minimum corner of the bounds to fill
 * @param max The maximum corner of the bounds to fill
 * @return NULL when the sections resolve, otherwise the reason they do not
 */
static const char* box_resolve_loft(
    const ecs_world_t *world,
    const Loft *loft,
    int steps,
    const ecs_vec_t *profile,
    int outer,
    ecs_vec_t *data,
    box_surface_data_t *d,
    vec3 min,
    vec3 max)
{
    const char *reason = NULL;
    const LoftSection *sections = ecs_vec_first(&loft->sections);
    const vec4 *points = ecs_vec_first(profile);
    int count = ecs_vec_count(profile);
    ecs_vec_t next;
    ecs_vec_init_t(NULL, &next, vec4, 0);
    d->p[4][0] = 24 + ecs_vec_count(data);
    for (int section = 0; !reason && section < ecs_vec_count(&loft->sections); section ++) {
        int next_outer = 0;
        const LoftSection *s = &sections[section];
        ecs_vec_clear(&next);
        if (!box_path_finite(s->offset, 3) || !box_path_finite(s->rotation, 3)) {
            reason = "section offsets and rotations must be finite";
            goto done;
        }

        if (!box_path_finite(s->scale, 2)) {
            reason = "section scale must be finite";
            goto done;
        }

        if (section) {
            reason = box_profile_resolve(world, s->profile, 0, steps, &next, &next_outer, NULL);
            if (reason) {
                goto done;
            }
        }

        const vec4 *samples = section ? ecs_vec_first(&next) : points;
        bool match = !section || (ecs_vec_count(&next) == count && next_outer == outer);
        for (int i = 0; match && i < count; i ++) {
            match = samples[i][2] == points[i][2] && samples[i][3] == points[i][3];
        }

        if (!match) {
            reason = "section profiles must have the same holes and point counts";
            goto done;
        }

        mat4 rotation;
        glm_euler_yxz(ECS_CONST_CAST(float*, s->rotation), rotation);
        for (int i = 0; !reason && i < count; i ++) {
            vec3 p = {samples[i][0] * s->scale[0], 0, samples[i][1] * s->scale[1]};
            glm_mat4_mulv3(rotation, p, 1, p);
            glm_vec3_add(p, ECS_CONST_CAST(float*, s->offset), p);
            if (!box_asset_append(data, (vec4){p[0], p[1], p[2], 0})) {
                reason = BOX_ASSET_FAILED;
            }

            glm_vec3_minv(min, p, min);
            glm_vec3_maxv(max, p, max);
        }
    }
done:
    ecs_vec_fini_t(NULL, &next, vec4);

    return reason;
}

/** Triangulate the caps of a profile and append the triangles.
 *
 * @param profile The resolved profile
 * @param outer Number of points of the outer path
 * @param data The asset buffer
 * @param d The surface to fill
 * @return NULL when the profile triangulates, otherwise the reason it does not
 */
static const char* box_resolve_caps(
    const ecs_vec_t *profile,
    int outer,
    ecs_vec_t *data,
    box_surface_data_t *d)
{
    const char *reason = NULL;
    ecs_vec_t triangles;
    ecs_vec_init_t(NULL, &triangles, int, 0);
    if (!box_triangulate(ecs_vec_first(profile), ecs_vec_count(profile), outer, &triangles)) {
        reason = "profile does not triangulate; keep holes inside the outer path and apart";
        goto done;
    }

    d->p[7][0] = 24 + ecs_vec_count(data);
    d->p[7][1] = ecs_vec_count(&triangles) / 3;
    const int *indices = ecs_vec_first(&triangles);
    for (int i = 0; !reason && i < ecs_vec_count(&triangles); i += 3) {
        if (!box_asset_append(data, (vec4){indices[i], indices[i + 1], indices[i + 2], 0})) {
            reason = BOX_ASSET_FAILED;
        }
    }
done:
    ecs_vec_fini_t(NULL, &triangles, int);

    return reason;
}

/** Resolve a Sweep, Loft, Lathe or ProfileExtrusion to its surface: pack its paths, sample its
 * profiles, build the frames of a Sweep, triangulate the caps and compute the bounds.
 *
 * A beveled ProfileExtrusion also gets the side normals of its profile, with its corners kept,
 * at the index in p[8][2]; they are the smooth normals of p[8][0] when the extrusion is smooth.
 *
 * @param world The world
 * @param value The value
 * @param kind The kind of the shape: 1 Sweep, 2 Loft, 3 Lathe, 7 ProfileExtrusion
 * @param rims Whether the value is a beveled ProfileExtrusion
 * @param d The surface to fill, zeroed when the value does not resolve
 * @param min The minimum corner of the bounds to fill
 * @param max The maximum corner of the bounds to fill
 * @return NULL when the value resolves, otherwise the reason it does not
 */
static const char* box_resolve(
    const ecs_world_t *world,
    const void *value,
    int kind,
    bool rims,
    box_surface_data_t *d,
    vec3 min,
    vec3 max)
{
    ecs_vec_t data, profile, corners;
    int outer = 0, count = 0;
    bool start = false, end = false;
    const char *reason = NULL;
    ecs_entity_t entity = 0, contour = 0;
    int steps = BOX_PATH_STEPS;
    ecs_vec_init_t(NULL, &data, vec4, 0);
    ecs_vec_init_t(NULL, &profile, vec4, 0);
    ecs_vec_init_t(NULL, &corners, int, 0);
    glm_vec3_broadcast(INFINITY, min);
    glm_vec3_broadcast(-INFINITY, max);
    if (kind == 3) {
        const Lathe *s = value;
        reason = box_resolve_lathe(world, s, &data, d, min, max);
        start = s->cap_start;
        end = s->cap_end;
    } else if (kind == 1) {
        const Sweep *s = value;
        entity = s->profile;
        contour = s->contour;
        steps = s->segments;
        start = s->cap_start && !contour;
        end = s->cap_end && !contour;
        reason = box_resolve_sweep(world, s, &data, d);
    } else if (kind == 2) {
        const Loft *s = value;
        if (ecs_vec_count(&s->sections) < 2) {
            reason = "at least two sections are required";
        } else {
            entity = ((const LoftSection*)ecs_vec_first(&s->sections))->profile;
            d->p[0][2] = ecs_vec_count(&s->sections);
        }

        steps = s->segments;
        start = s->cap_start;
        end = s->cap_end;
    } else {
        const ProfileExtrusion *s = value;
        entity = s->profile;
        if (!isfinite(s->depth)) {
            reason = "depth must be finite";
        }

        d->p[1][1] = fabsf(s->depth);
        start = s->cap_start;
        end = s->cap_end;
    }

    if (reason || kind == 3) {
        goto caps;
    }

    reason = box_profile_resolve(world, entity, contour, steps, &profile, &outer, &corners);
    if (reason) {
        goto done;
    }

    count = ecs_vec_count(&profile);
    d->p[5][0] = 24 + ecs_vec_count(&data);
    d->p[5][1] = count;
    d->p[5][2] = outer;
    d->p[1][0] = count > outer;
    const vec4 *points = ecs_vec_first(&profile);
    d->p[6][0] = d->p[6][2] = INFINITY;
    d->p[6][1] = d->p[6][3] = -INFINITY;
    for (int i = 0; !reason && i < count; i ++) {
        if (!box_asset_append(&data, points[i])) {
            reason = BOX_ASSET_FAILED;
        }

        d->p[6][0] = fminf(d->p[6][0], points[i][0]);
        d->p[6][1] = fmaxf(d->p[6][1], points[i][0]);
        d->p[6][2] = fminf(d->p[6][2], points[i][1]);
        d->p[6][3] = fmaxf(d->p[6][3], points[i][1]);
    }

    if (reason) {
        goto done;
    }

    if (kind == 1) {
        float radius = hypotf(fmaxf(fabsf(d->p[6][0]), fabsf(d->p[6][1])) * d->p[2][0],
            fmaxf(fabsf(d->p[6][2]), fabsf(d->p[6][3])) * d->p[2][1]);
        radius *= fmaxf(1, fabsf(d->p[1][1]));
        const vec4 *path = ecs_vec_first(&data);
        for (int i = 0; i < (int)d->p[4][1] * 4; i ++) {
            for (int j = 0; j < 3; j ++) {
                min[j] = fminf(min[j], path[i][j] - radius);
                max[j] = fmaxf(max[j], path[i][j] + radius);
            }
        }
    } else if (kind == 2) {
        reason = box_resolve_loft(world, value, steps, &profile, outer, &data, d, min, max);
    } else {
        min[0] = d->p[6][0]; max[0] = d->p[6][1];
        min[2] = d->p[6][2]; max[2] = d->p[6][3];
        min[1] = -d->p[1][1] * 0.5f; max[1] = -min[1];
        bool smooth = ((const ProfileExtrusion*)value)->smooth;
        if (smooth || rims) {
            d->p[8][0] = smooth ? 24 + ecs_vec_count(&data) : 0;
            d->p[8][2] = 24 + ecs_vec_count(&data);
            if (!box_profile_normals(points, ecs_vec_first(&corners), count, &data)) {
                reason = BOX_ASSET_FAILED;
            }
        }
    }
caps:
    if (!reason && kind != 3 && (start || end)) {
        reason = box_resolve_caps(&profile, outer, &data, d);
    }

    if (!reason && (!box_path_finite(min, 3) || !box_path_finite(max, 3))) {
        reason = "bounds must be finite";
    }

    if (reason) {
        goto done;
    }

    d->p[0][0] = kind;
    d->p[3][3] = 1 | (d->p[1][0] > 0 ? 2 : 0) | (start ? 4 : 0) | (end ? 8 : 0);
    d->asset_count = ecs_vec_count(&data);
    d->assets = ecs_vec_first(&data);
    if (kind == 1) {
        d->p[9][0] = box_surface_profile_length(d, 0);
        d->p[9][1] = count > outer ? box_surface_profile_length(d, 1) : 0;
    }

    data = (ecs_vec_t){0};
done:
    ecs_vec_fini_t(NULL, &data, vec4);
    ecs_vec_fini_t(NULL, &profile, vec4);
    ecs_vec_fini_t(NULL, &corners, int);
    if (reason) {
        *d = (box_surface_data_t){0};
        glm_vec3_zero(min);
        glm_vec3_zero(max);
    }

    return reason;
}

/** Rims of a beveled ProfileExtrusion, quantized */
typedef struct box_profile_bevel_t {
    float bottom;  /**< Radius of the edges of cap_start, 0 for none */
    float top;     /**< Radius of the edges of cap_end, 0 for none */
    int32_t steps; /**< Steps per rim */
} box_profile_bevel_t;

/** Key of a shape built from assets */
typedef struct box_asset_key_t {
    box_shape_key_t base; /**< Steps, rings, surface kind and shape kind, and proportions */
    uint64_t assets;      /**< Hash of the asset vectors of the surface */
    float ratio;          /**< Ratio of the scale of a Sweep */
    float rims[4];        /**< Rims, steps per rim and depth of a beveled ProfileExtrusion */
} box_asset_key_t;

/** Key of a Sweep, Loft, Lathe or ProfileExtrusion: the steps and rings, the regions and kind of
 * its resolved surface and a hash of the assets of the surface. A value that did not resolve
 * has a zero key.
 *
 * @param value The value
 * @param kind The kind of the shape
 * @param surface The resolved surface of the value
 * @param bevel The rims of a beveled ProfileExtrusion, NULL for none
 * @param key The key, a box_asset_key_t
 */
static void box_asset_key(const void *value, int kind, const box_surface_data_t *surface,
    const box_profile_bevel_t *bevel, box_shape_key_t *key)
{
    box_asset_key_t *k = (box_asset_key_t*)key;
    if (!surface || surface->p[0][0] == 0) {
        return;
    }
    const box_surface_data_t d = *surface;
    int segments = 0, rings = 0;
    if (kind == 1) {
        segments = ((const Sweep*)value)->segments; rings = ((const Sweep*)value)->rings;
    } else if (kind == 2) {
        segments = ((const Loft*)value)->segments; rings = ((const Loft*)value)->rings;
    } else if (kind == 3) {
        segments = ((const Lathe*)value)->segments; rings = ((const Lathe*)value)->rings;
    }
    /* A Sweep and a Loft keep the steps of the curved profile segments, which their generator
     * reads, a Lathe the steps around the axis */
    key->i[0] = kind == 1 || kind == 2 ? box_path_steps(segments) : box_shape_steps(segments, 32);
    key->i[1] = box_shape_steps(rings, 24);
    key->i[2] = (int)d.p[3][3];
    key->i[3] = kind;
    k->assets = box_hash_bytes(BOX_HASH_SEED, d.assets, d.asset_count * ECS_SIZEOF(vec4));
    if (kind == 1) {
        /* The texture coordinates around the profile follow its length with the scale, which
         * only the ratio of the scale changes */
        float sx = fabsf(d.p[2][0]), sy = fabsf(d.p[2][1]);
        k->ratio = sx > sy ? (sx ? sy / sx : 0) : (sy ? 2 - sx / sy : 0);
    }
    if (bevel) {
        /* The rims are in units while the mesh spans a unit depth, so the depth changes the
         * mesh */
        k->rims[0] = bevel->bottom;
        k->rims[1] = bevel->top;
        k->rims[2] = (float)bevel->steps;
        k->rims[3] = box_shape_quantize(d.p[1][1]);
    }
    key->f[2] = d.p[4][1];
    key->f[3] = d.p[4][3];
}

/** Generate the mesh of a key of a Sweep, Loft, Lathe or ProfileExtrusion from its resolved
 * surface, resolved with the steps of the key; the mesh keeps a copy of the surface assets.
 *
 * @param surface The resolved surface
 * @param kind The kind of the shape
 * @param key The key
 * @param mesh The mesh
 */
static void box_asset_generate(const box_surface_data_t *surface, int kind,
    const box_shape_key_t *key, box_mesh_t *mesh)
{
    if (!key->i[2] || !surface || surface->p[0][0] == 0) {
        return;
    }
    const box_surface_data_t d = *surface;
    int count = (int)d.p[5][1], outer = (int)d.p[5][2];
    int rows = kind == 7 ? 1 : key->i[1];
    /* A Sweep puts a ring on each corner of its path, the other rings at even lengths between */
    float *row_v = NULL, *row_p = NULL;
    if (kind == 1 && d.p[4][1] >= 2) {
        int segments = (int)d.p[4][1];
        float *corner_p = ecs_os_malloc_n(float, segments * 2);
        int corners = corner_p ?
            box_surface_sweep_corners(&d, corner_p, corner_p + segments) : 0;
        if (corners) {
            rows = rows > corners + 1 ? rows : corners + 1;
            row_v = ecs_os_malloc_n(float, (rows + 1) * 2);
        }
        if (row_v) {
            row_p = row_v + rows + 1;
            const float *corner_v = corner_p + segments;
            int anchor = 0;
            row_v[0] = 0;
            row_p[0] = -1;
            for (int c = 0; c <= corners; c ++) {
                int j = rows;
                float v = 1;
                if (c < corners) {
                    v = corner_v[c];
                    j = (int)roundf(v * rows);
                    j = (int)glm_clamp(j, anchor + 1, rows - corners + c);
                }
                for (int k = anchor + 1; k < j; k ++) {
                    row_v[k] = row_v[anchor] + (v - row_v[anchor]) * (k - anchor) / (j - anchor);
                    row_p[k] = -1;
                }
                row_v[j] = v;
                row_p[j] = c < corners ? corner_p[c] : -1;
                anchor = j;
            }
        }
        ecs_os_free(corner_p);
    }
    int edges = kind == 3 ? key->i[0] : count;
    int regions = (int)d.p[3][3];
    int64_t vertices = (int64_t)edges * (rows + 1) * 2 * (kind == 3 ? 4 : 1) + count * 2;
    int64_t indices = (int64_t)edges * rows * 6 * (kind == 3 ? 4 : 1) + (int64_t)count * 18;
    if (vertices > INT_MAX / (int)sizeof(box_vertex_t) ||
        indices > INT_MAX / (int)sizeof(uint32_t))
    {
        ecs_err("surface mesh capacity exceeded");
        ecs_os_free(row_v);
        return;
    }
    uint64_t total_size = (uint64_t)vertices * sizeof(box_vertex_t) +
        (uint64_t)indices * sizeof(uint32_t) + (uint64_t)d.asset_count * sizeof(vec4);
    if (total_size > INT_MAX) {
        ecs_err("surface mesh allocation exceeds capacity");
        ecs_os_free(row_v);
        return;
    }
    mesh->vertices = ecs_os_malloc_n(box_vertex_t, vertices);
    mesh->indices = ecs_os_malloc_n(uint32_t, indices);
    if (!mesh->vertices || !mesh->indices) {
        ecs_err("surface mesh allocation failed");
        ecs_os_free(row_v);
        box_mesh_fini(mesh);
        return;
    }
    mesh->vertex_capacity = (int32_t)vertices;
    mesh->index_capacity = (int32_t)indices;
    const vec4 *points = kind == 3 ? NULL : d.assets + (int)d.p[5][0] - 24;
    float ring_length[2] = {d.p[9][0], d.p[9][1]};
    float along[2] = {0, 0};
    for (int region = 0; region < (kind == 3 ? 4 : 1); region ++) {
        if (!(regions & (1 << region))) {
            continue;
        }
        int nrows = region >= 2 ? 1 : rows;
        for (int i = 0; i < edges; i ++) {
            int next = kind == 3 ? i + 1 : (int)points[i][3];
            if (next == i) {
                continue;
            }
            int inner = kind != 3 && i >= outer;
            int first = inner ? outer : 0;
            int n = kind == 3 ? edges : (inner ? count - outer : outer);
            if (kind == 1 && d.p[4][3] == 0) {
                n = count - 1;
            }
            float u0 = (float)(i - first) / n;
            float u1 = (float)(next - first) / n;
            float t0 = u0, t1 = u1;
            if (kind == 1 && ring_length[inner] > 0) {
                /* A Sweep maps its texture by the length around the profile, the closing edge
                 * of a ring included, and its rows sit at even lengths along the path */
                t0 = along[inner] / ring_length[inner];
                along[inner] += box_surface_profile_edge(&d, i);
                t1 = fminf(along[inner] / ring_length[inner], 1);
            }
            int base = mesh->vertex_count;
            for (int j = 0; j <= nrows; j ++) {
                for (int side = 0; side < 2; side ++) {
                    float u = side ? u1 : u0, v = (float)j / nrows;
                    float tu = side ? t1 : t0;
                    if (row_v && nrows == rows) {
                        v = row_v[j];
                    }
                    float pv = kind == 1 ? box_surface_sweep_parameter(&d, v) : v;
                    if (row_v && nrows == rows && row_p[j] >= 0) {
                        pv = row_p[j];
                    }
                    vec3 position = {u, pv, kind == 3 ? region : inner};
                    vec3 normal = {0};
                    if (kind == 7) {
                        int p = side ? next : i;
                        glm_vec3_copy((vec3){points[p][0], v - 0.5f, points[p][1]}, position);
                        glm_vec3_copy((vec3){points[next][1] - points[i][1], 0,
                            points[i][0] - points[next][0]}, normal);
                        glm_vec3_normalize(normal);
                        if (d.p[8][0] > 0) {
                            const vec4 *smooth = d.assets + (int)d.p[8][0] - 24;
                            glm_vec3_copy(side ? (vec3){smooth[next][0], 0, smooth[next][1]} :
                                (vec3){smooth[i][2], 0, smooth[i][3]}, normal);
                        }
                    }
                    box_mesh_vertex(mesh, position, normal, tu + (inner ? 2 : 0), v);
                }
            }
            for (int j = 0; j < nrows; j ++) {
                int a = base + j * 2, b = a + 2;
                if (kind == 3 && (region == 1 || region == 3)) {
                    box_mesh_triangle(mesh, a, a + 1, b);
                    box_mesh_triangle(mesh, a + 1, b + 1, b);
                } else {
                    box_mesh_triangle(mesh, a, b, a + 1);
                    box_mesh_triangle(mesh, a + 1, b, b + 1);
                }
            }
        }
    }
    if (kind != 3) {
        for (int side = 0; side < 2; side ++) {
            if (!(regions & (4 << side))) {
                continue;
            }
            int base = mesh->vertex_count;
            for (int i = 0; i < count; i ++) {
                vec3 p = {(float)i, 0, (float)(8 + side)};
                if (kind == 7) {
                    glm_vec3_copy((vec3){points[i][0], (float)side - 0.5f, points[i][1]}, p);
                }
                box_mesh_vertex(mesh, p, (vec3){0, side ? 1 : -1, 0}, points[i][0], points[i][1]);
            }
            const vec4 *triangles = d.assets + (int)d.p[7][0] - 24;
            for (int i = 0; i < (int)d.p[7][1]; i ++) {
                box_mesh_triangle(mesh, base + (int)triangles[i][0],
                    base + (int)triangles[i][side ? 2 : 1],
                    base + (int)triangles[i][side ? 1 : 2]);
            }
        }
    }
    ecs_os_free(row_v);
    mesh->surface_assets = ecs_os_memdup_n(d.assets, vec4, d.asset_count);
    mesh->surface_asset_count = d.asset_count;
}

/** Value of a Sweep, Loft or Lathe at a level of detail */
typedef union box_asset_value_t {
    Sweep sweep; /**< Sweep */
    Loft loft;   /**< Loft */
    Lathe lathe; /**< Lathe */
} box_asset_value_t;

/** Get the value of a Sweep, Loft, Lathe or ProfileExtrusion at a level of detail. Per level the
 * steps of the curved profile segments of a Sweep and a Loft halve down to 1, those around the
 * axis of a Lathe down to 3, and the rings down to 3.
 *
 * @param in The value, the level, and the kind of the shape as context
 * @param buf Storage for the value of a level
 * @return The value of the level
 */
static const void* box_asset_level(
    const box_shape_input_t *in,
    box_asset_value_t *buf)
{
    int kind = (int)(intptr_t)in->ctx;
    const void *result = in->value;
    if (in->level > 0 && kind == 1) {
        buf->sweep = *(const Sweep*)in->value;
        buf->sweep.segments = box_shape_lod_count(
            box_path_steps(buf->sweep.segments), 1, in->level);
        buf->sweep.rings = box_shape_lod_count(
            box_shape_steps(buf->sweep.rings, 24), 3, in->level);
        result = &buf->sweep;
    } else if (in->level > 0 && kind == 2) {
        buf->loft = *(const Loft*)in->value;
        buf->loft.segments = box_shape_lod_count(
            box_path_steps(buf->loft.segments), 1, in->level);
        buf->loft.rings = box_shape_lod_count(
            box_shape_steps(buf->loft.rings, 24), 3, in->level);
        result = &buf->loft;
    } else if (in->level > 0 && kind == 3) {
        buf->lathe = *(const Lathe*)in->value;
        buf->lathe.segments = box_shape_lod_count(
            box_shape_steps(buf->lathe.segments, 32), 3, in->level);
        buf->lathe.rings = box_shape_lod_count(
            box_shape_steps(buf->lathe.rings, 24), 3, in->level);
        result = &buf->lathe;
    }

    return result;
}

/** Key of a level of a Sweep, Loft, Lathe or ProfileExtrusion.
 *
 * @param in The value, the level, and the kind of the shape as context
 * @param key The key
 */
static void box_asset_shape_key(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    box_asset_value_t buf;
    box_asset_key(box_asset_level(in, &buf), (int)(intptr_t)in->ctx, in->surface, NULL, key);
}

/** Generate the mesh of a key of a Sweep, Loft, Lathe or ProfileExtrusion.
 *
 * @param in The resolved surface of the level of the key, and the kind of the shape as
 * context
 * @param key The key
 * @param mesh The mesh
 */
static void box_asset_shape_generate(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    box_asset_generate(in->surface, (int)(intptr_t)in->ctx, key, mesh);
}

/** Surface of a level of a Sweep, Loft, Lathe or ProfileExtrusion: its profile resolved with
 * the steps of the level, as box_asset_generate resolves it.
 *
 * @param in The value, the level, and the kind of the shape as context
 * @param d The surface to fill
 * @param min The minimum corner of the bounds to fill
 * @param max The maximum corner of the bounds to fill
 */
static void box_asset_shape_surface(
    const box_shape_input_t *in,
    box_surface_data_t *d,
    vec3 min,
    vec3 max)
{
    box_asset_value_t buf;
    box_resolve(in->world, box_asset_level(in, &buf), (int)(intptr_t)in->ctx, false, d, min,
        max);
}

/** Copy a Loft kept to generate its levels of detail from, with its own sections.
 *
 * @param dst The copy
 * @param src The Loft
 */
static void box_loft_value_copy(
    void *dst,
    const void *src)
{
    const Loft *from = src;
    Loft *to = dst;
    int32_t count = ecs_vec_count(&from->sections);
    *to = *from;
    ecs_vec_init_t(NULL, &to->sections, LoftSection, count);
    if (count) {
        ecs_vec_set_count_t(NULL, &to->sections, LoftSection, count);
        ecs_os_memcpy_n(ecs_vec_first(&to->sections), ecs_vec_first(&from->sections),
            LoftSection, count);
    }
}

/** Free the sections of a Loft copied with box_loft_value_copy.
 *
 * @param value The copy
 */
static void box_loft_value_fini(
    void *value)
{
    ecs_vec_fini_t(NULL, &((Loft*)value)->sections, LoftSection);
}

/** Get the rims of the Bevel of a ProfileExtrusion: radius or bottom for the edges of
 * cap_start and radius or top for those of cap_end, none for an end without a cap.
 *
 * @param value The ProfileExtrusion and the Bevel
 * @param out The rims
 */
static void box_profile_bevel_of(
    const box_bevel_extrusion_t *value,
    box_profile_bevel_t *out)
{
    const Bevel *bevel = &value->bevel;
    out->bottom = value->host.cap_start ?
        glm_max(box_shape_quantize(box_bevel_rim(bevel, bevel->bottom)), 0.0f) : 0.0f;
    out->top = value->host.cap_end ?
        glm_max(box_shape_quantize(box_bevel_rim(bevel, bevel->top)), 0.0f) : 0.0f;
    out->steps = box_bevel_segments(bevel);
}

/** Key of a level of a beveled ProfileExtrusion: the key of the extrusion with its rims and
 * the steps per rim in i[0], which the generator reads, at least 2 and halved per level.
 *
 * @param in The ProfileExtrusion and the Bevel, and the level
 * @param key The key
 */
static void box_profile_bevel_key(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    box_bevel_extrusion_t v = *(const box_bevel_extrusion_t*)in->value;
    box_profile_bevel_t bevel;
    if (in->level > 0) {
        v.bevel.segments = box_shape_lod_count(box_bevel_segments(&v.bevel), 2, in->level);
    }

    box_profile_bevel_of(&v, &bevel);
    box_asset_key(&v, 7, in->surface, &bevel, key);
    key->i[0] = bevel.steps;
}

/** Surface of a beveled ProfileExtrusion: the surface of the extrusion without the bevel, with
 * the side normals of its profile that the generator insets the rims along, and the rim radii
 * in p[2] so that picking hits the rounded caps through their triangles.
 *
 * @param in The ProfileExtrusion and the Bevel
 * @param d The surface parameters to fill
 * @param min The minimum corner of the bounds to fill
 * @param max The maximum corner of the bounds to fill
 */
static void box_profile_bevel_surface(
    const box_shape_input_t *in,
    box_surface_data_t *d,
    vec3 min,
    vec3 max)
{
    if (!box_resolve(in->world, in->value, 7, true, d, min, max)) {
        box_profile_bevel_t bevel;
        box_profile_bevel_of(in->value, &bevel);
        d->p[2][0] = bevel.bottom;
        d->p[2][1] = bevel.top;
    }
}

/** Check whether the Bevel of a ProfileExtrusion rounds no cap edge.
 *
 * @param value The ProfileExtrusion and the Bevel
 * @param ctx Unused
 * @return True when the extrusion resolves as a plain extrusion
 */
static bool box_profile_bevel_flat(
    const void *value,
    void *ctx)
{
    const box_bevel_extrusion_t *v = value;
    (void)ctx;
    box_profile_bevel_t bevel;
    box_profile_bevel_of(v, &bevel);

    return (bevel.bottom == 0.0f && bevel.top == 0.0f) || !isfinite(v->host.depth) ||
        v->host.depth == 0.0f;
}

/** Test whether a point lies inside one ring of a profile.
 *
 * @param ring The points of the rings, linked by the next index in w
 * @param count Number of points
 * @param id The ring, the z of its points
 * @param x The X coordinate of the point
 * @param z The Z coordinate of the point
 * @return True when the point lies inside the ring
 */
static bool box_profile_ring_contains(
    const vec4 *ring,
    int count,
    float id,
    float x,
    float z)
{
    bool inside = false;
    for (int i = 0; i < count; i ++) {
        const float *a = ring[i], *b = ring[(int)ring[i][3]];
        if (a[2] == id && (a[1] > z) != (b[1] > z) &&
            x < (b[0] - a[0]) * (z - a[1]) / (b[1] - a[1]) + a[0])
        {
            inside = !inside;
        }
    }

    return inside;
}

/** Test whether the rings of an inset profile are no longer valid: two edges that share no
 * point cross, a hole left the outer ring or a ring lies inside a hole.
 *
 * @param ring The points of the rings, linked by the next index in w
 * @param count Number of points
 * @param outer Number of points of the outer ring
 * @return True when the rings are not valid
 */
static bool box_profile_crosses(
    const vec4 *ring,
    int count,
    int outer)
{
    bool result = false;
    for (int i = 0; !result && i < count; i ++) {
        int a = (int)ring[i][3];
        for (int j = i + 1; !result && j < count; j ++) {
            int b = (int)ring[j][3];
            if (a == j || b == i || a == i || b == j) {
                continue;
            }

            result = box_intersects(ring[i], ring[a], ring[j], ring[b]);
        }
    }

    for (int h = outer; !result && h < count; h ++) {
        if (h > outer && ring[h][2] == ring[h - 1][2]) {
            continue;
        }

        result = !box_profile_ring_contains(ring, count, ring[0][2], ring[h][0], ring[h][1]);
        for (int g = 0; !result && g < count; g ++) {
            float id = ring[g][2];
            if (g >= outer && id != ring[h][2] && (g == outer || id != ring[g - 1][2])) {
                result = box_profile_ring_contains(ring, count, id, ring[0][0], ring[0][1]) ||
                    box_profile_ring_contains(ring, count, id, ring[h][0], ring[h][1]);
            }
        }
    }

    return result;
}

/** Inset the points of a profile by a distance along their offset directions.
 *
 * @param points The profile points, as box_profile_resolve() packs them
 * @param offsets The inset direction of each point
 * @param count Number of points
 * @param inset The distance
 * @param out The inset points, with the ring and the next index of the profile
 */
static void box_profile_inset(
    const vec4 *points,
    const vec2 *offsets,
    int count,
    float inset,
    vec4 *out)
{
    for (int i = 0; i < count; i ++) {
        out[i][0] = points[i][0] + offsets[i][0] * inset;
        out[i][1] = points[i][1] + offsets[i][1] * inset;
        out[i][2] = points[i][2];
        out[i][3] = points[i][3];
    }
}

/** Clamp the rim radius of a capped end of a beveled extrusion.
 *
 * The bound is deterministic: 0.9 times the smallest inset at which an edge of the profile
 * shrinks to zero length, then halved, up to 12 times and else 0, while the innermost rings
 * are not valid (see box_profile_crosses()).
 *
 * @param points The profile points
 * @param offsets The inset direction of each point
 * @param count Number of points
 * @param outer Number of points of the outer ring
 * @param limit The inset at which an edge shrinks to zero length
 * @param radius The authored radius
 * @param ring Scratch room for count points
 * @return The radius
 */
static float box_profile_bevel_clamp(
    const vec4 *points,
    const vec2 *offsets,
    int count,
    int outer,
    float limit,
    float radius,
    vec4 *ring)
{
    float result = glm_min(radius, 0.9f * limit);
    int tries = 0;
    for (; result > 0.0f && tries < 12; tries ++) {
        box_profile_inset(points, offsets, count, result, ring);
        if (!box_profile_crosses(ring, count, outer)) {
            break;
        }

        result *= 0.5f;
    }

    return tries < 12 ? result : 0.0f;
}

/** Append the cap of an end of an extrusion, triangulated on its innermost ring.
 *
 * @param mesh The mesh
 * @param ring The points of the ring
 * @param count Number of points
 * @param outer Number of points of the outer ring
 * @param side 0 for the bottom, 1 for the top
 */
static void box_profile_bevel_cap(
    box_mesh_t *mesh,
    const vec4 *ring,
    int count,
    int outer,
    int side)
{
    ecs_vec_t triangles;
    ecs_vec_init_t(NULL, &triangles, int, 0);
    if (box_triangulate(ring, count, outer, &triangles)) {
        int base = mesh->vertex_count;
        for (int i = 0; i < count; i ++) {
            box_mesh_vertex(mesh, (vec3){ring[i][0], (float)side - 0.5f, ring[i][1]},
                (vec3){0, side ? 1.0f : -1.0f, 0}, ring[i][0], ring[i][1]);
        }

        const int *indices = ecs_vec_first(&triangles);
        for (int i = 0; i + 2 < ecs_vec_count(&triangles); i += 3) {
            box_mesh_triangle(mesh, base + indices[i], base + indices[i + 1],
                base + indices[i + 2]);
        }
    }

    ecs_vec_fini_t(NULL, &triangles, int);
}

/** Generate the mesh of a beveled ProfileExtrusion.
 *
 * The bevel takes the place of the outer steps of each capped end: step k at angle phi insets
 * the profile by r * (1 - cos(phi)) and lowers the end by r * (1 - sin(phi)), each point
 * against its smooth normal, or along the mitre of its two edge normals at a corner.
 *
 * The rims belong to the wall of their contour. Their normals blend from the wall normal to the
 * cap normal and keep a small horizontal part at the cap, which only caps lack.
 *
 * @param in The ProfileExtrusion and the Bevel
 * @param key The key
 * @param mesh The mesh
 */
static void box_profile_bevel_generate(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    const box_bevel_extrusion_t *v = in->value;
    box_profile_bevel_t bevel;
    vec2 *offsets = NULL;
    vec4 *rings = NULL;
    box_profile_bevel_of(v, &bevel);
    if (!key->i[2] || !in->surface || in->surface->p[0][0] == 0 ||
        in->surface->p[8][2] <= 0)
    {
        goto done;
    }

    const box_surface_data_t d = *in->surface;

    int count = (int)d.p[5][1], outer = (int)d.p[5][2];
    const vec4 *points = d.assets + (int)d.p[5][0] - 24;
    const vec4 *smooth = d.p[8][0] > 0 ? d.assets + (int)d.p[8][0] - 24 : NULL;
    const vec4 *n = d.assets + (int)d.p[8][2] - 24;
    float depth = d.p[1][1];
    int regions = (int)d.p[3][3];
    int steps = key->i[0];
    offsets = ecs_os_malloc_n(vec2, count);
    rings = ecs_os_malloc_n(vec4, (size_t)count * (size_t)(2 * (steps + 1) + 1));
    float limit = INFINITY;
    for (int i = 0; i < count; i ++) {
        if (n[i][0] == n[i][2] && n[i][1] == n[i][3]) {
            offsets[i][0] = -n[i][0];
            offsets[i][1] = -n[i][1];
        } else {
            float den = glm_max(1.0f + n[i][0] * n[i][2] + n[i][1] * n[i][3], 0.05f);
            offsets[i][0] = -(n[i][0] + n[i][2]) / den;
            offsets[i][1] = -(n[i][1] + n[i][3]) / den;
        }
    }

    for (int i = 0; i < count; i ++) {
        int next = (int)points[i][3];
        float ex = points[next][0] - points[i][0], ey = points[next][1] - points[i][1];
        float shrink = -((offsets[next][0] - offsets[i][0]) * ex +
            (offsets[next][1] - offsets[i][1]) * ey);
        if (next != i && shrink > 0.0f) {
            limit = glm_min(limit, (ex * ex + ey * ey) / shrink);
        }
    }

    vec4 *scratch = rings + (size_t)count * (size_t)(2 * (steps + 1));
    float radii[2] = {
        box_profile_bevel_clamp(points, offsets, count, outer, limit, bevel.bottom, scratch),
        box_profile_bevel_clamp(points, offsets, count, outer, limit, bevel.top, scratch)
    };
    if (radii[0] + radii[1] > depth) {
        float scale = depth / (radii[0] + radii[1]);
        radii[0] *= scale;
        radii[1] *= scale;
    }

    float ends[2] = {-0.5f * depth + radii[0], 0.5f * depth - radii[1]};
    for (int side = 0; side < 2; side ++) {
        for (int k = 0; k <= steps; k ++) {
            float phi = 0.5f * BOX_PI * (float)k / (float)steps;
            float inset = k == steps ? radii[side] : radii[side] * (1.0f - cosf(phi));
            box_profile_inset(points, offsets, count, k ? inset : 0.0f,
                rings + (size_t)count * (size_t)(side * (steps + 1) + k));
        }
    }

    float wall_v[2] = {ends[0] / depth + 0.5f, ends[1] / depth + 0.5f};
    for (int i = 0; i < count; i ++) {
        int next = (int)points[i][3];
        if (next == i) {
            continue;
        }

        int inner = i >= outer;
        int first = inner ? outer : 0;
        int m = inner ? count - outer : outer;
        float us[2] = {(float)(i - first) / m + (inner ? 2 : 0),
            (float)(next - first) / m + (inner ? 2 : 0)};
        vec3 wall[2];
        for (int side = 0; side < 2; side ++) {
            glm_vec3_copy((vec3){points[next][1] - points[i][1], 0,
                points[i][0] - points[next][0]}, wall[side]);
            glm_vec3_normalize(wall[side]);
            if (smooth) {
                glm_vec3_copy(side ? (vec3){smooth[next][0], 0, smooth[next][1]} :
                    (vec3){smooth[i][2], 0, smooth[i][3]}, wall[side]);
            }
        }

        if (ends[1] - ends[0] > 1e-6f * depth) {
            int base = mesh->vertex_count;
            for (int j = 0; j < 2; j ++) {
                for (int side = 0; side < 2; side ++) {
                    const float *p = points[side ? next : i];
                    box_mesh_vertex(mesh, (vec3){p[0], ends[j] / depth, p[1]}, wall[side],
                        us[side], wall_v[j]);
                }
            }

            box_mesh_triangle(mesh, base, base + 2, base + 1);
            box_mesh_triangle(mesh, base + 1, base + 2, base + 3);
        }

        for (int end = 0; end < 2; end ++) {
            float r = radii[end], sign = end ? 1.0f : -1.0f;
            if (r <= 0.0f || !(regions & (4 << end))) {
                continue;
            }

            int base = mesh->vertex_count;
            for (int k = 0; k <= steps; k ++) {
                float phi = 0.5f * BOX_PI * (float)k / (float)steps;
                float c = k == steps ? 1e-3f : cosf(phi);
                float sn = k == 0 ? 0.0f : (k == steps ? 1.0f : sinf(phi));
                float y = k == 0 ? ends[end] :
                    sign * (k == steps ? 0.5f * depth : 0.5f * depth - r * (1.0f - sn));
                const vec4 *ring = rings + (size_t)count * (size_t)(end * (steps + 1) + k);
                float tv = wall_v[end] + sign * r * phi / depth;
                for (int side = 0; side < 2; side ++) {
                    const float *p = ring[side ? next : i];
                    vec3 normal = {wall[side][0] * c, sn * sign, wall[side][2] * c};
                    glm_vec3_normalize(normal);
                    box_mesh_vertex(mesh, (vec3){p[0], y / depth, p[1]}, normal, us[side], tv);
                }
            }

            for (int k = 0; k < steps; k ++) {
                int a = base + k * 2, b = a + 2;
                box_mesh_triangle(mesh, a, b, a + 1);
                box_mesh_triangle(mesh, a + 1, b, b + 1);
            }
        }
    }

    for (int end = 0; end < 2; end ++) {
        if (regions & (4 << end)) {
            const vec4 *ring = rings + (size_t)count * (size_t)(end * (steps + 1) +
                (radii[end] > 0.0f ? steps : 0));
            box_profile_bevel_cap(mesh, ring, count, outer, end);
        }
    }

    mesh->surface_assets = ecs_os_memdup_n(d.assets, vec4, d.asset_count);
    mesh->surface_asset_count = d.asset_count;
done:
    ecs_os_free(offsets);
    ecs_os_free(rings);
}

int32_t box_profile_region(
    const box_vertex_t *vertex)
{
    const float *n = vertex->normal;
    int32_t result = vertex->uv[0] >= 2.0f ? SurfaceInner : SurfaceOuter;
    if (n[0] == 0.0f && n[2] == 0.0f && n[1] != 0.0f) {
        result = n[1] > 0.0f ? SurfaceEnd : SurfaceStart;
    }

    return result;
}

bool box_profile_contains(
    const box_surface_data_t *d,
    float x,
    float z)
{
    bool result = false;
    if (d->assets) {
        result = box_polygon_contains(d->assets + (int)d->p[5][0] - 24, (int)d->p[5][1], x, z);
    }

    return result;
}

/** Constructor for Sweep that sets unit scale and taper with both caps enabled.
 *
 * @param ptr The component values
 * @param count Number of values
 * @param ti The type info
 */
static void box_sweep_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)ti;
    Sweep *values = ptr;
    for (int i = 0; i < count; i ++) {
        values[i] = (Sweep){.scale = {1, 1}, .taper = 1, .cap_start = true, .cap_end = true};
    }
}

/** Constructor for LoftSection that sets unit scale.
 *
 * @param ptr The component values
 * @param count Number of values
 * @param ti The type info
 */
static void box_section_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)ti;
    LoftSection *values = ptr;
    for (int i = 0; i < count; i ++) {
        values[i] = (LoftSection){.scale = {1, 1}};
    }
}

ECS_DECLARE(GeometryUses);

void box_geometry_uses_add(
    const ecs_world_t *world,
    ecs_vec_t *uses,
    ecs_entity_t asset)
{
    bool alive = asset && ecs_is_alive(world, asset);
    if (alive) {
        ecs_vec_append_t(NULL, uses, ecs_entity_t)[0] = asset;
    }

    const Profile2D *profile = alive ? ecs_get(world, asset, Profile2D) : NULL;
    if (profile) {
        if (profile->outer && ecs_is_alive(world, profile->outer)) {
            ecs_vec_append_t(NULL, uses, ecs_entity_t)[0] = profile->outer;
        }

        const ecs_entity_t *holes = ecs_vec_first(&profile->holes);
        for (int32_t i = 0; i < ecs_vec_count(&profile->holes); i ++) {
            if (holes[i] && ecs_is_alive(world, holes[i])) {
                ecs_vec_append_t(NULL, uses, ecs_entity_t)[0] = holes[i];
            }
        }
    }
}

void box_geometry_uses(
    const ecs_world_t *world,
    ecs_world_t *stage,
    ecs_entity_t e,
    const ecs_vec_t *uses)
{
    const ecs_entity_t *assets = ecs_vec_first(uses);
    int32_t count = ecs_vec_count(uses);
    const ecs_type_t *type = ecs_get_type(world, e);
    for (int32_t i = 0; type && i < type->count; i ++) {
        if (!ecs_id_match(type->array[i], ecs_pair(GeometryUses, EcsWildcard))) {
            continue;
        }

        bool used = false;
        for (int32_t j = 0; !used && j < count; j ++) {
            used = ecs_pair(GeometryUses, assets[j]) == type->array[i];
        }

        if (!used) {
            ecs_remove_id(stage, e, type->array[i]);
        }
    }

    for (int32_t j = 0; j < count; j ++) {
        if (!ecs_has_pair(world, e, GeometryUses, assets[j])) {
            ecs_add_pair(stage, e, GeometryUses, assets[j]);
        }
    }
}

/** List the paths and profiles a Sweep, Loft, Lathe or ProfileExtrusion refers to, those that
 * are deleted included.
 *
 * @param id The component of the value
 * @param value The value
 * @param refs Receives the assets, 0 for a reference that is not set
 */
static void box_asset_consumer_refs(
    ecs_id_t id,
    const void *value,
    ecs_vec_t *refs)
{
    if (id == ecs_id(Shell)) {
        ecs_vec_append_t(NULL, refs, ecs_entity_t)[0] = ((const Shell*)value)->roof;
    } else if (id == ecs_id(Sweep)) {
        const Sweep *s = value;
        ecs_vec_append_t(NULL, refs, ecs_entity_t)[0] = s->path;
        ecs_vec_append_t(NULL, refs, ecs_entity_t)[0] = s->contour;
        ecs_vec_append_t(NULL, refs, ecs_entity_t)[0] = s->profile;
    } else if (id == ecs_id(Loft)) {
        const Loft *s = value;
        const LoftSection *sections = ecs_vec_first(&s->sections);
        for (int32_t j = 0; j < ecs_vec_count(&s->sections); j ++) {
            ecs_vec_append_t(NULL, refs, ecs_entity_t)[0] = sections[j].profile;
        }
    } else if (id == ecs_id(Lathe)) {
        const Lathe *s = value;
        ecs_vec_append_t(NULL, refs, ecs_entity_t)[0] = s->profile;
        ecs_vec_append_t(NULL, refs, ecs_entity_t)[0] = s->inner;
    } else {
        ecs_vec_append_t(NULL, refs, ecs_entity_t)[0] =
            ((const ProfileExtrusion*)value)->profile;
    }
}

/** List the paths and profiles a Sweep, Loft, Lathe or ProfileExtrusion uses.
 *
 * @param world The world
 * @param id The component of the value
 * @param value The value
 * @param uses Receives the assets
 */
static void box_asset_consumer_uses(
    const ecs_world_t *world,
    ecs_id_t id,
    const void *value,
    ecs_vec_t *uses)
{
    ecs_vec_t refs;
    ecs_vec_init_t(NULL, &refs, ecs_entity_t, 0);
    box_asset_consumer_refs(id, value, &refs);
    const ecs_entity_t *assets = ecs_vec_first(&refs);
    for (int32_t i = 0; i < ecs_vec_count(&refs); i ++) {
        box_geometry_uses_add(world, uses, assets[i]);
    }

    ecs_vec_fini_t(NULL, &refs, ecs_entity_t);
}

/** Check whether an asset a shape refers to is deleted, or the outer path or a hole of it when it
 * is a Profile2D.
 *
 * @param world The world
 * @param asset The asset, 0 for none
 * @return Whether the asset or a path of its profile is deleted
 */
static bool box_asset_deleted(
    const ecs_world_t *world,
    ecs_entity_t asset)
{
    bool alive = !asset || ecs_is_alive(world, asset);
    const Profile2D *profile = asset && alive ? ecs_get(world, asset, Profile2D) : NULL;
    if (profile && profile->outer) {
        alive = ecs_is_alive(world, profile->outer);
    }

    const ecs_entity_t *holes = profile ? ecs_vec_first(&profile->holes) : NULL;
    int32_t count = profile ? ecs_vec_count(&profile->holes) : 0;
    for (int32_t i = 0; alive && i < count; i ++) {
        alive = !holes[i] || ecs_is_alive(world, holes[i]);
    }

    return !alive;
}

const char* box_asset_shape_error(
    const ecs_world_t *world,
    ecs_entity_t component,
    const void *value)
{
    ecs_vec_t refs;
    ecs_vec_init_t(NULL, &refs, ecs_entity_t, 0);
    box_asset_consumer_refs(component, value, &refs);
    const ecs_entity_t *assets = ecs_vec_first(&refs);
    bool deleted = false;
    for (int32_t i = 0; !deleted && i < ecs_vec_count(&refs); i ++) {
        deleted = box_asset_deleted(world, assets[i]);
    }

    ecs_vec_fini_t(NULL, &refs, ecs_entity_t);

    int kind = 7;
    if (component == ecs_id(Sweep)) {
        kind = 1;
    } else if (component == ecs_id(Loft)) {
        kind = 2;
    } else if (component == ecs_id(Lathe)) {
        kind = 3;
    }

    const char *reason = NULL;
    if (!deleted) {
        box_surface_data_t d = {0};
        vec3 min, max;
        reason = box_resolve(world, value, kind, false, &d, min, max);
        ecs_os_free(d.assets);
    }

    return reason;
}

/** Observer that records the paths and profiles a Sweep, Loft, Lathe or ProfileExtrusion uses
 * as GeometryUses pairs of the entity that owns it.
 *
 * @param it The observer iterator
 */
static void box_asset_consumer_set(
    ecs_iter_t *it)
{
    int32_t count = ecs_field_is_self(it, 0) ? it->count : 0;
    ecs_id_t id = ecs_field_id(it, 0);
    size_t size = (size_t)ecs_field_size(it, 0);
    const char *values = ecs_field_w_size(it, size, 0);
    ecs_vec_t uses;
    ecs_vec_init_t(NULL, &uses, ecs_entity_t, 0);
    for (int32_t i = 0; i < count; i ++) {
        ecs_vec_clear(&uses);
        box_asset_consumer_uses(it->world, id, values + size * (size_t)i, &uses);
        const Sweep *s = (const Sweep*)(values + size * (size_t)i);
        if (id == ecs_id(Sweep) && !s->path) {
            for (ecs_entity_t e = it->entities[i]; e; e = ecs_get_parent(it->world, e)) {
                if (ecs_has(it->world, e, Path3D)) {
                    box_geometry_uses_add(it->world, &uses, e);
                    break;
                }
            }
        }

        box_geometry_uses(it->world, it->stage, it->entities[i], &uses);
    }

    ecs_vec_fini_t(NULL, &uses, ecs_entity_t);
}

/** Observer that resolves the surfaces whose asset is deleted again once it is gone: deleting
 * an asset removes the GeometryUses pairs of its surfaces before its components.
 *
 * A pair that a surface drops because it no longer uses the asset leaves the surface alone, and
 * so does a world that quits, which deletes the surfaces too.
 *
 * @param it The observer iterator
 */
static void box_asset_user_removed(
    ecs_iter_t *it)
{
    ecs_entity_t components[] = {
        ecs_id(Sweep), ecs_id(Loft), ecs_id(Lathe), ecs_id(ProfileExtrusion), ecs_id(Shell)};
    int32_t count = it->other_table && !ecs_should_quit(it->world) ? it->count : 0;
    ecs_vec_t uses;
    ecs_vec_init_t(NULL, &uses, ecs_entity_t, 0);
    for (int32_t i = 0; i < count; i ++) {
        ecs_entity_t e = it->entities[i];
        for (int c = 0; c < 5; c ++) {
            bool used = false;
            const void *value = ecs_table_has_id(it->world, it->other_table, components[c]) ?
                ecs_get_id(it->world, e, components[c]) : NULL;
            ecs_vec_clear(&uses);
            if (value) {
                box_asset_consumer_uses(it->world, components[c], value, &uses);
            }

            const ecs_entity_t *assets = ecs_vec_first(&uses);
            for (int32_t j = 0; !used && j < ecs_vec_count(&uses); j ++) {
                used = ecs_pair(GeometryUses, assets[j]) == it->event_id;
            }

            if (used) {
                ecs_modified_id(it->stage, e, components[c]);
            }
        }
    }

    ecs_vec_fini_t(NULL, &uses, ecs_entity_t);
}

/** Observer that marks the surfaces that use a changed or removed path or profile modified,
 * which resolves them again once the change is done. A world that quits, which deletes the
 * surfaces too, leaves them alone.
 *
 * @param it The observer iterator
 */
static void box_asset_changed(
    ecs_iter_t *it)
{
    ecs_entity_t components[] = {
        ecs_id(Sweep), ecs_id(Loft), ecs_id(Lathe), ecs_id(ProfileExtrusion), ecs_id(Shell)};
    int32_t count = ecs_should_quit(it->world) ? 0 : it->count;
    for (int32_t j = 0; j < count; j ++) {
        ecs_iter_t users = ecs_each_id(it->world, ecs_pair(GeometryUses, it->entities[j]));
        while (ecs_each_next(&users)) {
            for (int32_t i = 0; i < users.count; i ++) {
                ecs_entity_t e = users.entities[i];
                for (int c = 0; c < 5; c ++) {
                    if (ecs_owns_id(it->world, e, components[c])) {
                        ecs_modified_id(it->stage, e, components[c]);
                    }
                }
            }
        }
    }
}

void box_geometry_profiles_init(
    ecs_world_t *world)
{
    ecs_set_hooks(world, Sweep, {.ctor = box_sweep_ctor});
    ecs_set_hooks(world, LoftSection, {.ctor = box_section_ctor});
    box_owned_hooks(world, Loft, BOX_OWNED_VEC(Loft, sections, LoftSection));
    box_owned_hooks(world, Profile2D, BOX_OWNED_VEC(Profile2D, holes, ecs_entity_t));
    ecs_add_pair(world, ecs_id(Profile2D), EcsOnInstantiate, EcsInherit);
    const struct {
        ecs_entity_t component;
        int kind;
    } shapes[] = {
        { ecs_id(Sweep), 1 }, { ecs_id(Loft), 2 }, { ecs_id(Lathe), 3 },
        { ecs_id(ProfileExtrusion), 7 }
    };
    for (int i = 0; i < 4; i ++) {
        box_shape_register(world, &(box_shape_desc_t){.component = shapes[i].component,
            .key = box_asset_shape_key, .generate = box_asset_shape_generate,
            .surface = box_asset_shape_surface, .ctx = (void*)(intptr_t)shapes[i].kind,
            .lod = shapes[i].kind != 7, .key_size = ECS_SIZEOF(box_asset_key_t)});
    }

    box_shape_t *loft = box_mesh_cache_shape(box_mesh_cache_of(world), ecs_id(Loft));
    if (loft) {
        loft->value_copy = box_loft_value_copy;
        loft->value_fini = box_loft_value_fini;
    }

    box_geometry_bevel_host(world, &(box_shape_desc_t){.key = box_profile_bevel_key,
        .generate = box_profile_bevel_generate, .surface = box_profile_bevel_surface,
        .lod = true, .key_size = ECS_SIZEOF(box_asset_key_t)},
        ecs_id(ProfileExtrusion), ECS_SIZEOF(ProfileExtrusion),
        (ecs_size_t)offsetof(box_bevel_extrusion_t, bevel), ECS_SIZEOF(box_bevel_extrusion_t),
        box_profile_bevel_flat);
    ECS_TAG_DEFINE(world, GeometryUses);
    ecs_add_id(world, GeometryUses, EcsRelationship);
    ecs_add_pair(world, GeometryUses, EcsOnInstantiate, EcsDontInherit);
    ecs_entity_t consumers[] = {
        ecs_id(Sweep), ecs_id(Loft), ecs_id(Lathe), ecs_id(ProfileExtrusion), ecs_id(Shell)};
    for (int i = 0; i < 5; i ++) {
        ecs_observer(world, {.query.terms = {{.id = consumers[i]}},
            .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
            .events = {EcsOnSet}, .callback = box_asset_consumer_set});
    }

    ecs_observer(world, {.query.terms = {{.id = ecs_pair(GeometryUses, EcsWildcard)}},
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = {EcsOnRemove}, .callback = box_asset_user_removed});
    ecs_entity_t assets[] = {ecs_id(Path2D), ecs_id(Path3D), ecs_id(Profile2D),
        ecs_id(PathPoints), ecs_id(Roof)};
    for (int i = 0; i < 5; i ++) {
        ecs_observer(world, {.query.terms = {{.id = assets[i]}},
            .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
            .events = {EcsOnSet, EcsOnRemove}, .callback = box_asset_changed});
    }
}
