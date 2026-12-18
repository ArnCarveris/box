/**
 * @file geometry/surfaces.c
 * @brief Parametric surface shapes (ellipsoid shell, torus shell, beveled prism).
 */

#include "mesh_cache.h"
#include <math.h>

int box_shape_steps(
    int value,
    int fallback)
{
    return value <= 0 ? fallback : (int)glm_clamp(value, 3, 256);
}

/** Generate a grid of (u, v, region) vertices for each enabled surface region.
 *
 * @param in The shape component (unused).
 * @param key The cache key with step counts and the enabled region mask.
 * @param mesh Output mesh.
 */
static void box_surface_grid(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    (void)in;
    int nu = key->i[0], nv = key->i[1], regions = key->i[2];
    for (int region = 0; region < 8; region ++) {
        if (!(regions & (1 << region))) {
            continue;
        }

        int rows = region < 2 ? nv : 1;
        int base = mesh->vertex_count;
        for (int y = 0; y <= rows; y ++) {
            for (int x = 0; x <= nu; x ++) {
                float u = (float)x / nu, v = (float)y / rows;
                box_mesh_vertex(mesh, (vec3){u, v, (float)region}, (vec3){0}, u, v);
            }
        }

        bool reverse = region == 1 || region == 3 || region == 4 || region == 7;
        for (int y = 0; y < rows; y ++) {
            for (int x = 0; x < nu; x ++) {
                int a = base + y * (nu + 1) + x, b = a + nu + 1;
                if (reverse) {
                    box_mesh_triangle(mesh, a, a + 1, b);
                    box_mesh_triangle(mesh, a + 1, b + 1, b);
                } else {
                    box_mesh_triangle(mesh, a, b, a + 1);
                    box_mesh_triangle(mesh, a + 1, b, b + 1);
                }
            }
        }
    }
}

/** Build the side and cap triangles of a prism.
 *
 * @param in Input shape and generation settings
 * @param key Mesh key
 * @param mesh Mesh data
 */
static void box_prism_grid(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    if (!key->i[2]) {
        goto done;
    }

    const vec4 *p = in->surface->p;
    if (p[1][2] > 0) {
        box_surface_grid(in, key, mesh);
        goto done;
    }

    float depth = p[1][1], bevel = p[1][0];
    int sides = (int)p[0][2], cols = sides * 4;
    const float edge[] = {0, 0.125f, 0.5f, 0.875f};
    float u[17];
    for (int x = 0; x <= cols; x ++) {
        u[x] = ((float)(x / 4) + edge[x % 4]) / sides;
    }

    const float rows[] = {0, 1.0f / 6, 0.25f, 1.0f / 3, 2.0f / 3, 0.75f, 5.0f / 6, 1};
    int last = -1;
    for (int y = 0; y < 8 && depth > 0; y ++) {
        float v = rows[y];
        if (!bevel && v != 0.25f && v != 0.75f) {
            continue;
        }

        if (bevel * 2 >= depth && v > 0.25f && v < 0.75f) {
            last = -1;
            continue;
        }

        int row = mesh->vertex_count;
        for (int x = 0; x <= cols; x ++) {
            box_mesh_vertex(mesh, (vec3){u[x], v, 0}, (vec3){0}, u[x], v);
            if (last >= 0 && x) {
                box_mesh_triangle(mesh, last + x - 1, row + x - 1, last + x);
                box_mesh_triangle(mesh, last + x, row + x - 1, row + x);
            }
        }

        last = row;
    }

    for (int region = 2; region <= 3; region ++) {
        box_mesh_vertex(mesh, (vec3){0, 1, (float)region}, (vec3){0}, 0, 1);
        for (int x = 1; x <= cols; x ++) {
            int center = mesh->vertex_count;
            box_mesh_vertex(mesh, (vec3){u[x], 0, (float)region}, (vec3){0}, u[x], 0);
            box_mesh_vertex(mesh, (vec3){u[x], 1, (float)region}, (vec3){0}, u[x], 1);
            int winding = region == 2 ? 1 : -1;
            box_mesh_triangle(mesh, center, center - winding, center + winding);
        }
    }
done:
    return;
}

static void box_surface_key(box_shape_key_t *key, int segments, int rings,
    bool hollow, bool start, bool end)
{
    key->i[0] = box_shape_steps(segments, 32);
    key->i[1] = box_shape_steps(rings, 24);
    key->i[2] = 1 | (hollow ? 2 : 0) | (start ? 4 : 0) | (end ? 8 : 0);
}

static void box_shell_key(box_shape_key_t *key, int segments, int rings,
    float thickness, bool rims)
{
    box_surface_key(key, segments, rings, thickness > 0, false, false);
    if (rims && thickness > 0) {
        key->i[2] |= 0xf0;
    }
}

/** Compute the mesh cache key of a level of an EllipsoidShell or a TorusShell: the steps
 * halve per level, at least 3 each.
 *
 * @param in The shell and the level, its context nonzero for a TorusShell
 * @param key Output cache key.
 */
static void box_shell_key_of(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    if (in->ctx) {
        const TorusShell *s = in->value;
        box_shell_key(key, s->segments, s->rings, s->thickness, s->rims);
    } else {
        const EllipsoidShell *s = in->value;
        box_shell_key(key, s->segments, s->rings, s->thickness, s->rims);
    }

    key->i[0] = box_shape_lod_count(key->i[0], 3, in->level);
    key->i[1] = box_shape_lod_count(key->i[1], 3, in->level);
}

/** Fill the surface parameters and local bounds for a ellipsoid shell.
 *
 * @param in The EllipsoidShell component.
 * @param d Output surface parameters.
 * @param min Output minimum bound.
 * @param max Output maximum bound.
 */
static void box_ellipsoid_data(
    const box_shape_input_t *in,
    box_surface_data_t *d,
    vec3 min,
    vec3 max)
{
    const EllipsoidShell *s = in->value;
    box_shape_key_t key = {0};
    box_shell_key(&key, s->segments, s->rings, s->thickness, s->rims);
    d->p[0][0] = 4;
    d->p[3][3] = (float)key.i[2];
    float smallest = fminf(fabsf(s->radius[0]), fminf(fabsf(s->radius[1]), fabsf(s->radius[2])));
    d->p[1][0] = glm_clamp(s->thickness, 0, smallest);
    glm_vec4_copy((vec4){s->longitude_start, s->longitude_end, s->latitude_start,
        s->latitude_end}, d->p[2]);
    for (int j = 0; j < 3; j ++) {
        d->p[3][j] = max[j] = fabsf(s->radius[j]);
        min[j] = -max[j];
    }
}

/** Fill the surface parameters and local bounds for a torus shell.
 *
 * @param in The TorusShell component.
 * @param d Output surface parameters.
 * @param min Output minimum bound.
 * @param max Output maximum bound.
 */
static void box_torus_shell_data(
    const box_shape_input_t *in,
    box_surface_data_t *d,
    vec3 min,
    vec3 max)
{
    const TorusShell *s = in->value;
    box_shape_key_t key = {0};
    box_shell_key(&key, s->segments, s->rings, s->thickness, s->rims);
    d->p[0][0] = 5;
    d->p[3][3] = (float)key.i[2];
    d->p[1][0] = glm_clamp(s->thickness, 0, fabsf(s->tube));
    glm_vec4_copy((vec4){s->ring_start, s->ring_end, s->tube_start, s->tube_end}, d->p[2]);
    d->p[3][0] = fabsf(s->radius);
    d->p[3][1] = fabsf(s->tube);
    glm_vec3_copy((vec3){fabsf(s->radius) + fabsf(s->tube), fabsf(s->tube),
        fabsf(s->radius) + fabsf(s->tube)}, max);
    glm_vec3_negate_to(max, min);
}

const char* box_prism_footprint_error(
    const BeveledPrism *prism)
{
    int count = ecs_vec_count(&prism->footprint);
    const char *result = NULL;
    if (count != 3 && count != 4) {
        result = "footprint needs 3 or 4 vertices";
        goto done;
    }

    const vec2 *points = ecs_vec_first(&prism->footprint);
    float sign = 0;
    for (int i = 0; i < count && !result; i ++) {
        const float *a = points[i], *b = points[(i + 1) % count], *c = points[(i + 2) % count];
        float cross = (b[0] - a[0]) * (c[1] - b[1]) - (b[1] - a[1]) * (c[0] - b[0]);
        if (!isfinite(cross) || fabsf(cross) < 0.000001f || (i && sign * cross < 0)) {
            result = "footprint must be finite, convex, and nondegenerate";
        }

        sign = cross;
    }

done:
    return result;
}

/** Compute the mesh cache key for a beveled prism.
 *
 * @param in The BeveledPrism component.
 * @param key Output cache key.
 */
static void box_prism_key(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    const BeveledPrism *s = in->value;
    int count = ecs_vec_count(&s->footprint);
    box_surface_key(key, count * 8, 12, false, true, true);
    if (box_prism_footprint_error(s)) {
        key->i[2] = 0;
    }
}

/** Compute the local bounds of a beveled prism from its surface parameters.
 *
 * A corner of the side wall moves along the bisector of its edges as the wall insets, and the
 * inset and the shift are linear in the height between the bottom bevel, the straight part and
 * the top bevel, so the corners at those four heights bound the prism.
 *
 * @param d The surface parameters, with the footprint in the winding the surface uses
 * @param count Number of footprint corners
 * @param min Output minimum bound
 * @param max Output maximum bound
 */
static void box_prism_bounds(
    const box_surface_data_t *d,
    int count,
    vec3 min,
    vec3 max)
{
    float bevel = d->p[1][0], depth = d->p[1][1], inset = d->p[1][2];
    float fraction = bevel / fmaxf(depth, 0.000001f);
    float heights[4] = { 0.0f, fraction, 1.0f - fraction, 1.0f };
    glm_vec3_broadcast(INFINITY, min);
    glm_vec3_broadcast(-INFINITY, max);
    for (int i = 0; i < count; i ++) {
        const float *point = d->p[4 + i];
        const float *previous = d->p[4 + (i + count - 1) % count];
        const float *next = d->p[4 + (i + 1) % count];
        vec2 incoming = { point[0] - previous[0], point[2] - previous[2] };
        vec2 outgoing = { next[0] - point[0], next[2] - point[2] };
        glm_vec2_normalize(incoming);
        glm_vec2_normalize(outgoing);
        vec2 a = { -incoming[1], incoming[0] }, b = { -outgoing[1], outgoing[0] };
        float scale = 1.0f / fmaxf(1.0f + glm_vec2_dot(a, b), 0.000001f);
        for (int h = 0; h < 4; h ++) {
            float height = heights[h];
            float edge = fminf(height, 1.0f - height) * depth;
            float amount = (inset * height + fmaxf(bevel - edge, 0.0f)) * scale;
            vec3 corner = {
                point[0] + (a[0] + b[0]) * amount + d->p[2][0] * height,
                (height - 0.5f) * depth,
                point[2] + (a[1] + b[1]) * amount + d->p[2][1] * height
            };
            glm_vec3_minv(min, corner, min);
            glm_vec3_maxv(max, corner, max);
        }
    }
}

/** Fill the surface parameters and local bounds for a beveled prism.
 *
 * @param in The BeveledPrism component.
 * @param d Output surface parameters.
 * @param min Output minimum bound.
 * @param max Output maximum bound.
 */
static void box_prism_data(
    const box_shape_input_t *in,
    box_surface_data_t *d,
    vec3 min,
    vec3 max)
{
    const BeveledPrism *s = in->value;
    int count = ecs_vec_count(&s->footprint);
    if (box_prism_footprint_error(s)) {
        goto done;
    }

    const vec2 *points = ecs_vec_first(&s->footprint);
    d->p[0][0] = 6;
    d->p[0][2] = count;
    d->p[3][3] = 1 | 4 | 8;
    d->p[1][0] = glm_clamp(s->bevel, 0, fabsf(s->depth) * 0.5f);
    d->p[1][1] = fabsf(s->depth);
    d->p[1][2] = fmaxf(s->inset, 0);
    d->p[2][0] = s->offset[0];
    d->p[2][1] = s->offset[1];
    float area = 0;
    for (int i = 0; i < count; i ++) {
        area += points[i][0] * points[(i + 1) % count][1] -
            points[(i + 1) % count][0] * points[i][1];
    }

    for (int i = 0; i < count; i ++) {
        int index = area > 0 ? i : count - 1 - i;
        d->p[4 + i][0] = points[index][0];
        d->p[4 + i][2] = points[index][1];
        d->p[8][0] += points[i][0] / count;
        d->p[8][2] += points[i][1] / count;
    }

    box_prism_bounds(d, count, min, max);

done:
    return;
}

bool box_surface_evaluate(const ecs_world_t *world, ecs_entity_t entity,
    SurfaceRegion region, float u, float v, box_surface_sample_t *sample)
{
    if (!sample || !entity || !ecs_is_alive(world, entity)) {
        return false;
    }

    const ShapeMesh *shape = ecs_get(world, entity, ShapeMesh);
    const ShapeSurface *surface = ecs_get(world, entity, ShapeSurface);
    if (!shape || !shape->mesh || !surface || surface->surface.p[0][0] == 0 || region < 0 ||
        region > 7 || !isfinite(u) || !isfinite(v) || u < 0 || u > 1 || v < 0 || v > 1)
    {
        return false;
    }
    if (!((int)surface->surface.p[3][3] & (1 << region))) {
        return false;
    }
    int kind = (int)surface->surface.p[0][0];
    if ((kind == 1 || kind == 2) && (region == SurfaceStart || region == SurfaceEnd)) {
        const float *bounds = surface->surface.p[6];
        if (!box_profile_contains(&surface->surface, bounds[0] + (bounds[1] - bounds[0]) * u,
            bounds[2] + (bounds[3] - bounds[2]) * v))
        {
            return false;
        }
    }
    if (kind == 1 && region <= SurfaceInner) {
        /* The walls of a Sweep take u and v as fractions of the length around the profile and
         * along the path, as its texture coordinates run */
        u = box_surface_profile_parameter(&surface->surface, u, region);
        v = box_surface_sweep_parameter(&surface->surface, v);
    }
    box_surface_sample(&surface->surface, region, u, v, sample);
    if (surface->surface.p[0][0] == 7 && region >= 2 &&
        !box_profile_contains(&surface->surface, sample->position[0], sample->position[2]))
    {
        return false;
    }
    for (int j = 0; j < 3; j ++) {
        if (!shape->scale[j]) {
            return false;
        }
        sample->position[j] *= shape->scale[j];
        sample->normal[j] /= shape->scale[j];
        sample->tangent[j] *= shape->scale[j];
    }
    glm_vec3_normalize(sample->normal);
    glm_vec3_normalize(sample->tangent);

    return true;
}

void box_geometry_surfaces_init(
    ecs_world_t *world)
{
    box_owned_hooks(world, BeveledPrism, BOX_OWNED_VEC(BeveledPrism, footprint, vec2));
    box_shape_register(world, &(box_shape_desc_t){.component = ecs_id(EllipsoidShell),
        .key = box_shell_key_of, .generate = box_surface_grid, .surface = box_ellipsoid_data,
        .lod = true});
    box_shape_register(world, &(box_shape_desc_t){.component = ecs_id(TorusShell),
        .key = box_shell_key_of, .generate = box_surface_grid, .surface = box_torus_shell_data,
        .ctx = (void*)(intptr_t)1, .lod = true});
    box_shape_register(world, &(box_shape_desc_t){.component = ecs_id(BeveledPrism),
        .key = box_prism_key, .generate = box_prism_grid, .surface = box_prism_data});
}
