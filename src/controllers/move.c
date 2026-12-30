/**
 * @file controllers/move.c
 * @brief Moves a controller capsule through its scene: slide, step up and ground probe.
 *
 * A short move reads the shapes around its swept capsule from the spatial index once; a long one
 * reads them per stretch ahead, sized to how crowded the scene is, until the region read no
 * longer covers a chunk ahead.
 *
 * The motion goes in steps of half the radius, or as far as the capsule is clear of every shape
 * (conservative advancement); a step only tests shapes its sweep overlaps and pushes out after.
 */

#include "controllers.h"
#include "move_sector.h"
#include "../spatial/spatial.h"
#include "../terrain/terrain.h"
#include <math.h>

/** Times a step pushes the capsule out of the shapes it reaches into */
#define BOX_MOVE_PUSHES (4)

/** Longest step of a move as a fraction of the radius */
#define BOX_MOVE_FRACTION (0.5f)

/** Even steps a move is split into at the most, a longer move advances conservatively */
#define BOX_MOVE_STEPS (8)

/** Overlap a contact needs before it counts */
#define BOX_MOVE_EPS (1e-5f)

/** Overlap a body may have and still fit */
#define BOX_MOVE_FIT (1e-4f)

/** Margin around the swept capsule within which shapes are read */
#define BOX_MOVE_MARGIN (0.05f)

/** Steps a long move advances at the most; one that needs more stops short, never skips */
#define BOX_MOVE_SWEEPS (1024)

/** Shortest stretch of a long move, in half radii, that it reads the shapes for at once */
#define BOX_MOVE_CHUNK (16)

/** Stretches of BOX_MOVE_CHUNK the first read of a long move covers */
#define BOX_MOVE_AHEAD (4)

/** Shapes a read may hold before a long move reads them for a shorter stretch */
#define BOX_MOVE_CROWD (64)

/** Contact normals a move keeps to clip the velocity with */
#define BOX_MOVE_NORMALS (8)

/** Depth the drop of a step sinks into the shape it lands on, so the push finds the contact */
#define BOX_MOVE_SINK (1e-3f)

/** Points under the footprint of a body that search the floor: the centre and four on the rim */
#define BOX_MOVE_FEET (5)

/** Distance of the rim points of the footprint from the centre, as a fraction of the radius */
#define BOX_MOVE_RIM (0.7f)

/** Distance around a resting body within which a mover makes it move again */
#define BOX_MOVE_REST_PAD (0.5f)

/** Terrains a move collides with at the most */
#define BOX_MOVE_TERRAINS (4)

/** Samples along each axis of the grid, a radius to each side of the lower cap, on which a move
 * searches the nearest point of a terrain */
#define BOX_MOVE_TERRAIN_GRID (5)

/** Times the nearest point of a terrain is moved towards the foot of the cap on its plane */
#define BOX_MOVE_TERRAIN_REFINE (3)

/** A shape a move can reach, with its bounds */
typedef struct box_move_shape_t {
    box_collider_t collider; /**< The shape */
    vec3 min;                /**< Minimum corner of its world bounds */
    vec3 max;                /**< Maximum corner of its world bounds */
} box_move_shape_t;

/** State of one move: the shapes around it and what it touched */
typedef struct box_move_t {
    ecs_world_t *world;                /**< The world */
    const box_controller_body_t *body; /**< The body */
    dvec3 origin;                      /**< World position the positions of the move are
                                        *   relative to, the feet where it started */
    ControllerScratch *scratch;        /**< Scratch of the reads of the shapes */
    ecs_vec_t shapes;                  /**< box_move_shape_t of the region */
    vec3 region_min;                   /**< Minimum corner of the box the shapes were read for */
    vec3 region_max;                   /**< Maximum corner of the box the shapes were read for */
    bool region;                       /**< The shapes were read */
    bool borrowed;                     /**< The shapes belong to the move this one forked from */
    float ahead;                       /**< Stretch of motion the next read starts from */
    float floor;                       /**< Height of the feet where the step started */
    vec3 normals[BOX_MOVE_NORMALS];    /**< Normals of the contacts */
    int32_t normal_count;              /**< Normals kept */
    bool ground;                       /**< A contact was walkable */
    ecs_entity_t ground_shape;         /**< Shape of the last walkable contact, 0 for a terrain */
    bool wall;                         /**< A contact was too steep to stand on */
    bool support;                      /**< Rest on edges as well, the drop of a step */
    vec3 back;                         /**< Unit way back along the motion, zero for none */
    box_terrain_sampler_t terrains[BOX_MOVE_TERRAINS]; /**< Samplers of the terrains of the
                                        *   scene */
    ecs_entity_t terrain_ids[BOX_MOVE_TERRAINS]; /**< The terrains of the samplers, that the
                                         *   sector of the body owns */
    int32_t terrain_count;             /**< Terrains in terrains */
    box_sector_scope_t sector;         /**< Sector the body moves in, which owns what it hits */
} box_move_t;

/** Context of a ray that searches the ground below a body */
typedef struct box_move_ray_t {
    const ecs_world_t *world;          /**< The world */
    ControllerScratch *scratch;        /**< Scratch that keeps the faces of the meshes */
    const box_controller_body_t *body; /**< The body */
    dvec3 feet;                        /**< World position of the feet, the origin of the ray
                                        *   is relative to it */
    vec3 origin;                       /**< Origin of the ray */
} box_move_ray_t;

/** Get the segment of the capsule of a body at a position.
 *
 * @param body The body
 * @param pos The feet
 * @param a Receives the center of the lower cap
 * @param b Receives the center of the upper cap
 */
static void box_move_segment(
    const box_controller_body_t *body,
    const vec3 pos,
    vec3 a,
    vec3 b)
{
    float top = body->height - body->radius;
    a[0] = b[0] = pos[0];
    a[2] = b[2] = pos[2];
    a[1] = pos[1] + body->radius;
    b[1] = pos[1] + (top > body->radius ? top : body->radius);
}

/** Get the box the capsule of a body sweeps over a motion, grown by a pad.
 *
 * @param body The body
 * @param pos The feet before the motion
 * @param motion The motion
 * @param pad Distance the box grows by beyond the capsule
 * @param min Receives the minimum corner
 * @param max Receives the maximum corner
 */
static void box_move_sweep(
    const box_controller_body_t *body,
    const vec3 pos,
    const vec3 motion,
    float pad,
    vec3 min,
    vec3 max)
{
    vec3 a, b;
    int32_t i;
    box_move_segment(body, pos, a, b);
    for (i = 0; i < 3; i ++) {
        min[i] = fminf(a[i], a[i] + motion[i]) - body->radius - pad;
        max[i] = fmaxf(b[i], b[i] + motion[i]) + body->radius + pad;
    }
}

/** Test whether two boxes overlap.
 *
 * @param amin Minimum corner of the first box
 * @param amax Maximum corner of the first box
 * @param bmin Minimum corner of the second box
 * @param bmax Maximum corner of the second box
 * @return true when they overlap
 */
static bool box_move_overlap(
    const vec3 amin,
    const vec3 amax,
    const vec3 bmin,
    const vec3 bmax)
{
    return amin[0] <= bmax[0] && amax[0] >= bmin[0] && amin[1] <= bmax[1] &&
        amax[1] >= bmin[1] && amin[2] <= bmax[2] && amax[2] >= bmin[2];
}

/** Read the shapes overlapping a box from the index of the scene, replacing the ones read.
 *
 * @param m The move, its shapes and region are written
 * @param min Minimum corner of the box
 * @param max Maximum corner of the box
 * @param crowd Most shapes the box may hold, the shapes are not read when it holds more
 * @return false when the box holds more than crowd shapes
 */
static bool box_move_gather(
    box_move_t *m,
    const vec3 min,
    const vec3 max,
    int32_t crowd)
{
    ecs_vec_t *found = &m->scratch->found;
    int32_t i, count;
    bool result = false;
    vec3 world_min, world_max;
    ecs_vec_clear(found);
    for (i = 0; i < 3; i ++) {
        world_min[i] = (float)(m->origin[i] + (double)min[i]);
        world_max[i] = (float)(m->origin[i] + (double)max[i]);
        world_min[i] = nextafterf(world_min[i], -INFINITY);
        world_max[i] = nextafterf(world_max[i], INFINITY);
    }

    count = box_spatial_overlap_shapes(m->world, m->body->scene, world_min, world_max,
        &m->sector, found);
    if (count > crowd) {
        goto done;
    }

    if (m->borrowed) {
        ecs_vec_init_t(NULL, &m->shapes, box_move_shape_t, count);
        m->borrowed = false;
    }

    ecs_vec_clear(&m->shapes);
    for (i = 0; i < count; i ++) {
        const box_spatial_shape_t *shape = ecs_vec_get_t(found, box_spatial_shape_t, i);
        box_move_shape_t s;
        if ((shape->owner && shape->owner == m->body->entity) ||
            !box_collider_solid(m->world, shape->entity))
        {
            continue;
        }

        box_collider_resolve(m->world, m->scratch, shape, m->origin, &s.collider);
        glm_vec3_copy(s.collider.min, s.min);
        glm_vec3_copy(s.collider.max, s.max);
        *ecs_vec_append_t(NULL, &m->shapes, box_move_shape_t) = s;
    }

    glm_vec3_copy(ECS_CONST_CAST(float*, min), m->region_min);
    glm_vec3_copy(ECS_CONST_CAST(float*, max), m->region_max);
    m->region = true;
    result = true;

done:
    return result;
}
/** Find the terrains of the scene of a body that its sector owns.
 *
 * @param world The world
 * @param body The body
 * @param sector The sector of the body
 * @param out Receives at most BOX_MOVE_TERRAINS terrains
 * @return Terrains written
 */
static int32_t box_move_terrains(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const box_sector_scope_t *sector,
    ecs_entity_t *out)
{
    int32_t i, count = box_terrain_scene(world, body->scene, out, BOX_MOVE_TERRAINS);
    int32_t result = 0;

    for (i = 0; i < count; i ++) {
        if (box_sector_scope_admits(world, sector, out[i])) {
            out[result ++] = out[i];
        }
    }

    return result;
}

/** Make sure the shapes read cover what the capsule can reach over a motion.
 *
 * When the shapes read do not cover the box, the move reads the shapes of the box grown by the
 * step and probe heights, which its steps and probes then also reach.
 *
 * A box that holds more than BOX_MOVE_CROWD shapes is read for a quarter of the motion instead,
 * down to least. The next read starts from twice the stretch that worked, or from the whole
 * motion when it held an eighth of that or less.
 *
 * @param m The move
 * @param pos The feet before the motion
 * @param motion The motion, shortened to the stretch the shapes cover
 * @param least Shortest stretch to read the shapes for
 * @param slack Distance the box may reach beyond the shapes read, for what pushes moved it
 */
static void box_move_cover(
    box_move_t *m,
    const vec3 pos,
    vec3 motion,
    float least,
    float slack)
{
    const box_controller_body_t *body = m->body;
    float len = glm_vec3_norm(motion);
    bool done = false;
    vec3 min, max;
    while (!done) {
        box_move_sweep(body, pos, motion, BOX_MOVE_MARGIN - BOX_MOVE_FIT - slack, min, max);
        done = m->region && min[0] >= m->region_min[0] && min[1] >= m->region_min[1] &&
            min[2] >= m->region_min[2] && max[0] <= m->region_max[0] &&
            max[1] <= m->region_max[1] && max[2] <= m->region_max[2];
        glm_vec3_subs(min, BOX_MOVE_FIT + slack, min);
        glm_vec3_adds(max, BOX_MOVE_FIT + slack, max);
        min[1] -= body->probe;
        max[1] += body->step;
        done = done || box_move_gather(m, min, max, len > least ? BOX_MOVE_CROWD : INT32_MAX);
        if (!done) {
            float shorter = fmaxf(len * 0.25f, least);
            glm_vec3_scale(motion, shorter / len, motion);
            len = shorter;
        } else if (ecs_vec_count(&m->shapes) * 8 <= BOX_MOVE_CROWD) {
            m->ahead = FLT_MAX;
        } else {
            m->ahead = len * 2;
        }
    }
}

/** Find how far along a direction the capsule stays inside the region of the shapes read.
 *
 * @param m The move
 * @param pos The feet
 * @param dir The unit direction
 * @return Distance along dir the sweep stays inside the region, negative when pos is outside
 */
static float box_move_covered(
    const box_move_t *m,
    const vec3 pos,
    const vec3 dir)
{
    vec3 still = { 0, 0, 0 }, lo, hi;
    float result = m->region ? FLT_MAX : -1;
    int32_t i;
    box_move_sweep(m->body, pos, still, BOX_MOVE_MARGIN - BOX_MOVE_FIT, lo, hi);
    for (i = 0; i < 3 && result >= 0; i ++) {
        if (lo[i] < m->region_min[i] || hi[i] > m->region_max[i]) {
            result = -1;
        } else if (dir[i] > 0) {
            result = fminf(result, (m->region_max[i] - hi[i]) / dir[i]);
        } else if (dir[i] < 0) {
            result = fminf(result, (lo[i] - m->region_min[i]) / -dir[i]);
        }
    }

    return result;
}

/** Start a move: read the shapes the capsule can reach on its first stretch.
 *
 * A first stretch that holds few shapes is read again for the whole motion, so a long move
 * through an open scene steps without stopping at the end of the first read.
 *
 * @param world The world
 * @param m The move, initialized
 * @param body The body
 * @param origin World position the positions of the move are relative to
 * @param start The feet before the move, relative to the origin
 * @param motion The motion of the move
 */
static void box_move_init(
    ecs_world_t *world,
    box_move_t *m,
    const box_controller_body_t *body,
    const dvec3 origin,
    const vec3 start,
    const vec3 motion)
{
    float chunk = body->radius * BOX_MOVE_FRACTION * BOX_MOVE_CHUNK;
    float len = glm_vec3_norm(ECS_CONST_CAST(float*, motion));
    vec3 first;
    ecs_os_memset_t(m, 0, box_move_t);
    m->world = world;
    m->body = body;
    m->scratch = ecs_singleton_get_mut(world, ControllerScratch);
    box_dvec3_copy(origin, m->origin);
    m->ahead = chunk * BOX_MOVE_AHEAD;
    dvec3 feet = {
        origin[0] + (double)start[0], origin[1] + (double)start[1], origin[2] + (double)start[2]
    };
    int32_t i;
    box_move_sector_find(world, body, feet, &m->sector);
    m->terrain_count = box_move_terrains(world, body, &m->sector, m->terrain_ids);
    for (i = 0; i < m->terrain_count; i ++) {
        const box_terrain_sampler_t *sm = &m->terrains[i];
        double pad = (double)body->radius * 2.0;
        box_terrain_sampler_init(world, m->terrain_ids[i], &m->terrains[i]);
        double x0 = feet[0] - sm->origin[0];
        double z0 = feet[2] - sm->origin[2];
        double x1 = x0 + motion[0], z1 = z0 + motion[2];
        box_terrain_request(world, m->terrain_ids[i], fmin(x0, x1) - pad, fmin(z0, z1) - pad,
            fmax(x0, x1) + pad, fmax(z0, z1) + pad);
    }

    ecs_vec_init_t(NULL, &m->shapes, box_move_shape_t, 0);
    glm_vec3_scale(ECS_CONST_CAST(float*, motion), len > m->ahead ? m->ahead / len : 1.0f, first);
    box_move_cover(m, start, first, chunk, 0);
    if (len > chunk * BOX_MOVE_AHEAD && m->ahead == FLT_MAX) {
        glm_vec3_copy(ECS_CONST_CAST(float*, motion), first);
        box_move_cover(m, start, first, chunk, 0);
    }
}

/** Copy a move for an attempt that may replace it; it borrows the shapes until it reads its own.
 *
 * @param m The move
 * @param out The copy
 */
static void box_move_fork(
    const box_move_t *m,
    box_move_t *out)
{
    *out = *m;
    out->borrowed = true;
}

/** Free the shapes of a move, unless it borrows them.
 *
 * @param m The move
 */
static void box_move_fini(
    box_move_t *m)
{
    if (!m->borrowed) {
        ecs_vec_fini_t(NULL, &m->shapes, box_move_shape_t);
    }
}

/** Let a move take the shapes an attempt it forked read for itself.
 *
 * @param m The move
 * @param attempt The attempt, which keeps a borrowed reference
 */
static void box_move_take(
    box_move_t *m,
    box_move_t *attempt)
{
    if (!attempt->borrowed) {
        box_move_fini(m);
        m->shapes = attempt->shapes;
        m->borrowed = false;
        m->region = attempt->region;
        m->ahead = attempt->ahead;
        glm_vec3_copy(attempt->region_min, m->region_min);
        glm_vec3_copy(attempt->region_max, m->region_max);
        attempt->borrowed = true;
    }
}

/** Test whether the body can stand on a contact.
 *
 * The drop of a step also rests on an edge of a surface the body can stand on, no higher than
 * the step above where the step started, as Unreal's StepUp reverts a step whose impact point
 * is above MaxStepHeight; it rests on the flank of a round shape only when the whole shape is.
 *
 * @param m The move
 * @param contact The contact
 * @param point Height of the point of the shape the contact reaches deepest
 * @return true when the contact holds the body up
 */
static bool box_move_ground(
    const box_move_t *m,
    const box_collider_contact_t *contact,
    float point)
{
    const box_controller_body_t *body = m->body;
    bool result = contact->normal[1] >= BOX_CONTROLLER_WALKABLE;
    if (m->support) {
        result = contact->normal[1] >= BOX_CONTROLLER_SUPPORT &&
            contact->surface[1] >= BOX_CONTROLLER_WALKABLE &&
            point <= m->floor + body->step + BOX_MOVE_FIT;
    }

    return result;
}

/** Remember a contact normal and whether the body can stand on it, and on which shape.
 *
 * @param m The move
 * @param contact The contact
 * @param point Height of the point of the shape the contact reaches deepest
 * @param shape The shape of the contact, 0 for a terrain
 */
static void box_move_touch(
    box_move_t *m,
    const box_collider_contact_t *contact,
    float point,
    ecs_entity_t shape)
{
    bool ground = box_move_ground(m, contact, point);
    m->ground |= ground;
    m->ground_shape = ground ? shape : m->ground_shape;
    m->wall |= !ground;
    if (m->normal_count < BOX_MOVE_NORMALS) {
        glm_vec3_copy(ECS_CONST_CAST(float*, contact->normal), m->normals[m->normal_count ++]);
    }
}

/** Test whether an upright body treats a contact as a wall: too steep to stand on, not a ceiling.
 *
 * @param m The move
 * @param n The normal of the contact
 * @return true when the contact is steep
 */
static bool box_move_steep(
    const box_move_t *m,
    const vec3 n)
{
    return m->body->upright && n[1] >= 0 && n[1] < BOX_CONTROLLER_WALKABLE &&
        (n[0] != 0 || n[2] != 0);
}

/** Get the ground of a terrain below a point of a move, relative to the origin of the move.
 *
 * @param m The move
 * @param terrain The sampler of the terrain
 * @param x X relative to the origin of the move
 * @param z Z relative to the origin of the move
 * @param y Receives Y of the surface relative to the origin of the move, may be NULL
 * @param normal Receives the unit normal, may be NULL
 * @return Whether the terrain is resident there
 */
static bool box_move_terrain_ground(
    const box_move_t *m,
    const box_terrain_sampler_t *terrain,
    float x,
    float z,
    float *y,
    vec3 normal)
{
    double world_y = 0.0;
    bool result = box_terrain_sampler_ground(ECS_CONST_CAST(box_terrain_sampler_t*, terrain),
        m->origin[0] + (double)x, m->origin[2] + (double)z, &world_y, normal);
    if (y) {
        *y = (float)(world_y - m->origin[1]);
    }

    return result;
}

/** Find the signed distance between the lower cap of the capsule and the surface of a terrain.
 *
 * The nearest of a grid of points of the surface around the cap, a radius to each side, moves
 * to below the foot of the cap center on the plane of the surface there, which finds the
 * nearest point of a plane at once.
 *
 * The distance to it and the direction from it to the center of the cap give the contact; a
 * cap whose center is below the surface is as deep as the plane of the surface above it says.
 *
 * @param m The move
 * @param terrain The sampler of the terrain
 * @param a Center of the lower cap
 * @param normal Receives the direction from the surface towards the cap
 * @param surface Receives the normal of the surface at the nearest point
 * @return The gap, negative by the depth when they overlap, FLT_MAX where the terrain is not
 * resident
 */
static float box_move_terrain_separation(
    const box_move_t *m,
    const box_terrain_sampler_t *terrain,
    const vec3 a,
    vec3 normal,
    vec3 surface)
{
    float r = m->body->radius, y = 0, best = FLT_MAX, result = FLT_MAX;
    vec3 n, p = { 0, 0, 0 }, pn = { 0, 1, 0 }, d;
    int32_t i, j;
    if (!box_move_terrain_ground(m, terrain, a[0], a[2], &y, n)) {
        goto done;
    }

    if (a[1] <= y) {
        glm_vec3_copy(n, normal);
        glm_vec3_copy(n, surface);
        result = -(y - a[1]) * n[1] - r;
        goto done;
    }

    for (i = 0; i < BOX_MOVE_TERRAIN_GRID; i ++) {
        for (j = 0; j < BOX_MOVE_TERRAIN_GRID; j ++) {
            float fx = (float)i / (float)(BOX_MOVE_TERRAIN_GRID - 1) * 2.0f - 1.0f;
            float fz = (float)j / (float)(BOX_MOVE_TERRAIN_GRID - 1) * 2.0f - 1.0f;
            vec3 s = { a[0] + r * fx, 0, a[2] + r * fz };
            float len;
            if (!box_move_terrain_ground(m, terrain, s[0], s[2], &s[1], NULL)) {
                continue;
            }

            glm_vec3_sub(ECS_CONST_CAST(float*, a), s, d);
            len = glm_vec3_norm(d);
            if (len < best) {
                best = len;
                glm_vec3_copy(s, p);
            }
        }
    }

    if (best < FLT_MAX) {
        box_move_terrain_ground(m, terrain, p[0], p[2], NULL, pn);
    }

    for (i = 0; i < BOX_MOVE_TERRAIN_REFINE && best < FLT_MAX; i ++) {
        vec3 s, sn;
        float len;
        glm_vec3_sub(ECS_CONST_CAST(float*, a), p, d);
        glm_vec3_copy(ECS_CONST_CAST(float*, a), s);
        glm_vec3_muladds(pn, -glm_vec3_dot(d, pn), s);
        if (!box_move_terrain_ground(m, terrain, s[0], s[2], &s[1], sn)) {
            break;
        }

        glm_vec3_sub(ECS_CONST_CAST(float*, a), s, d);
        len = glm_vec3_norm(d);
        if (len >= best) {
            break;
        }

        best = len;
        glm_vec3_copy(s, p);
        glm_vec3_copy(sn, pn);
    }

    if (best < FLT_MAX) {
        result = best - r;
        glm_vec3_sub(ECS_CONST_CAST(float*, a), p, d);
        if (best > BOX_MOVE_EPS && d[1] > 0) {
            glm_vec3_scale(d, 1.0f / best, normal);
        } else {
            glm_vec3_copy(pn, normal);
        }

        glm_vec3_copy(pn, surface);
    }

done:
    return result;
}

/** Find how far the capsule reaches into the surface of a terrain.
 *
 * @param m The move
 * @param terrain The sampler of the terrain
 * @param a Center of the lower cap
 * @param out The contact, written when the capsule overlaps the surface
 * @return true when it does
 */
static bool box_move_terrain_push(
    const box_move_t *m,
    const box_terrain_sampler_t *terrain,
    const vec3 a,
    box_collider_contact_t *out)
{
    vec3 normal, surface;
    float gap = box_move_terrain_separation(m, terrain, a, normal, surface);
    bool result = gap < 0;
    if (result) {
        glm_vec3_copy(normal, out->normal);
        glm_vec3_copy(surface, out->surface);
        out->depth = -gap;
        out->round = false;
    }

    return result;
}

/** The deepest contact of the capsule at a position and the steep ones */
typedef struct box_move_contacts_t {
    const box_move_t *m;         /**< The move */
    const box_move_shape_t *s;   /**< Shape the contacts are of, NULL for a terrain */
    box_collider_contact_t *out; /**< The deepest contact */
    float *steep;                /**< Sum of the normals of the steep contacts */
    float depth;                 /**< Depth of the deepest contact, 0 when there is none */
    ecs_entity_t found;          /**< Shape of the deepest contact, 0 for a terrain or none */
} box_move_contacts_t;

/** Count a contact of the capsule: keep it when it is the deepest, add it to the steep ones.
 *
 * A contact the body rests on by overhanging a round shape holds it only while the whole shape
 * is below the step from where the step started.
 *
 * @param contact The contact
 * @param ctx The contacts, box_move_contacts_t
 */
static void box_move_contact(
    const box_collider_contact_t *contact,
    void *ctx)
{
    box_move_contacts_t *c = ctx;
    const box_move_t *m = c->m;
    box_collider_contact_t touch = *contact;
    if (touch.round && c->s && c->s->max[1] > m->floor + m->body->step + BOX_MOVE_FIT) {
        glm_vec3_copy(touch.normal, touch.surface);
    }

    if (box_move_steep(m, touch.normal)) {
        glm_vec3_add(c->steep, touch.normal, c->steep);
    }

    if (touch.depth > c->depth) {
        c->depth = touch.depth;
        c->found = c->s ? c->s->collider.entity : 0;
        *c->out = touch;
    }
}

/** Find the deepest contact of the capsule at a position.
 *
 * @param m The move
 * @param pos The feet
 * @param out Receives the deepest contact
 * @param steep Receives the sum of the normals of the steep contacts, see box_move_steep
 * @param shape Receives the shape of the deepest contact, 0 for a terrain, may be NULL
 * @return The depth of the deepest contact, 0 when there is none
 */
static float box_move_deepest(
    const box_move_t *m,
    const vec3 pos,
    box_collider_contact_t *out,
    vec3 steep,
    ecs_entity_t *shape)
{
    const box_move_shape_t *s = ecs_vec_first_t(&m->shapes, box_move_shape_t);
    int32_t i, count = ecs_vec_count(&m->shapes);
    vec3 a, b, min, max, still = { 0, 0, 0 };
    box_move_contacts_t c = { .m = m, .out = out, .steep = steep };
    glm_vec3_zero(steep);
    box_move_segment(m->body, pos, a, b);
    box_move_sweep(m->body, pos, still, BOX_MOVE_EPS, min, max);
    for (i = 0; i < count; i ++) {
        if (box_move_overlap(min, max, s[i].min, s[i].max)) {
            c.s = &s[i];
            box_collider_push(&s[i].collider, a, b, m->body->radius, m->back, m->support,
                box_move_contact, &c);
        }
    }

    c.s = NULL;
    for (i = 0; i < m->terrain_count; i ++) {
        box_collider_contact_t contact;
        if (box_move_terrain_push(m, &m->terrains[i], a, &contact)) {
            box_move_contact(&contact, &c);
        }
    }

    if (shape) {
        *shape = c.found;
    }

    return c.depth;
}

/** Push the capsule out of the shapes it reaches into, the deepest contact first.
 *
 * A contact the body can stand on lifts it straight up, so standing on a slope does not slide.
 * An upright body is pushed off a surface too steep to stand on horizontally, like off a wall,
 * so walking or jumping into a steep slope does not climb it.
 *
 * Steep surfaces touched at once that together face up enough to stand on (a valley, a slope
 * against a wall) hold the body like ground, as Jolt's CharacterVirtual does; only those facing
 * up by BOX_CONTROLLER_SUPPORT lift it, as lifting it off a wall a hair from vertical launches it.
 *
 * @param m The move
 * @param pos The feet, written in place
 * @param rest Motion still to go, loses what pushes into the contacts, may be NULL
 */
static void box_move_push(
    box_move_t *m,
    vec3 pos,
    vec3 rest)
{
    bool again = true;
    int32_t i;
    for (i = 0; i < BOX_MOVE_PUSHES && again; i ++) {
        box_collider_contact_t contact;
        float *n = contact.normal;
        vec3 steep, away;
        ecs_entity_t shape = 0;
        float depth = box_move_deepest(m, pos, &contact, steep, &shape);
        float flat = 0, d = 0, point = 0;
        bool crease = false;
        again = depth > BOX_MOVE_EPS;
        if (!again) {
            continue;
        }

        point = pos[1] + m->body->radius - n[1] * (m->body->radius - depth);
        flat = sqrtf(n[0] * n[0] + n[2] * n[2]);
        glm_vec3_copy(n, away);
        if (box_move_steep(m, n)) {
            glm_vec3_normalize(steep);
            crease = steep[1] >= BOX_CONTROLLER_WALKABLE;
        }

        if (n[1] >= (m->support ? BOX_CONTROLLER_SUPPORT : BOX_CONTROLLER_WALKABLE)) {
            pos[1] += depth / n[1];
        } else if (crease && n[1] >= BOX_CONTROLLER_SUPPORT) {
            pos[1] += depth / n[1];
            glm_vec3_copy(steep, contact.normal);
            glm_vec3_copy(steep, contact.surface);
        } else if (box_move_steep(m, n)) {
            away[0] = n[0] / flat;
            away[1] = 0;
            away[2] = n[2] / flat;
            glm_vec3_muladds(away, depth / flat, pos);
        } else {
            glm_vec3_muladds(n, depth, pos);
        }

        d = rest ? glm_vec3_dot(rest, away) : 0;
        if (d < 0) {
            glm_vec3_muladds(away, -d, rest);
        }

        box_move_touch(m, &contact, point, shape);
    }
}

/** Find how far the capsule can move along a direction before it can touch a shape.
 *
 * Conservative advancement (box_collider_clearance): the capsule cannot reach a convex shape,
 * or a face of a mesh, before it crosses the plane that separates them, which it approaches
 * at the speed of the direction along the normal of that plane.
 *
 * A shape the capsule already touches limits the move only while it moves into it, by as much
 * as a push can undo.
 *
 * @param m The move
 * @param pos The feet
 * @param dir The unit direction of the motion
 * @param limit Depth a push can always undo
 * @param reach Distance along dir beyond which shapes do not matter
 * @return Distance along dir that reaches into no shape further than a push undoes
 */
static float box_move_clearance(
    const box_move_t *m,
    const vec3 pos,
    const vec3 dir,
    float limit,
    float reach)
{
    const box_move_shape_t *s = ecs_vec_first_t(&m->shapes, box_move_shape_t);
    int32_t i, count = ecs_vec_count(&m->shapes);
    float result = FLT_MAX;
    vec3 a, b, n, min, max, motion;
    box_move_segment(m->body, pos, a, b);
    glm_vec3_scale(ECS_CONST_CAST(float*, dir), reach, motion);
    box_move_sweep(m->body, pos, motion, BOX_MOVE_EPS, min, max);
    for (i = 0; i < count && result > 0; i ++) {
        if (box_move_overlap(min, max, s[i].min, s[i].max)) {
            result = fminf(result, box_collider_clearance(&s[i].collider, a, b, m->body->radius,
                m->back, dir, limit, fminf(reach, result)));
        }
    }

    for (i = 0; i < m->terrain_count && result > 0; i ++) {
        vec3 surface;
        float gap = box_move_terrain_separation(m, &m->terrains[i], a, n, surface), approach;
        if (gap == FLT_MAX) {
            continue;
        }

        approach = -glm_vec3_dot(ECS_CONST_CAST(float*, dir), n);
        gap = gap > 0 ? gap : fmaxf(gap + limit, 0);
        if (approach > 0 && gap < result * approach) {
            result = gap / approach;
        }
    }

    return result;
}

/** Move the capsule by a motion, pushing it out after every step.
 *
 * A motion of a few times half the radius goes in even steps the push can always undo. A
 * longer one advances conservatively: a step goes as far as the capsule is clear of every
 * shape and at least half the radius, so no length of motion skips over a shape.
 *
 * The rest of the motion loses what pushes into the shapes a step touched (collide and slide).
 * A step only tests the shapes its sweep overlaps, read for the stretch ahead (box_move_cover).
 *
 * @param m The move
 * @param pos The feet, written in place
 * @param motion The motion, a non-finite one does not move
 */
static void box_move_slide(
    box_move_t *m,
    vec3 pos,
    const vec3 motion)
{
    float len = glm_vec3_norm(ECS_CONST_CAST(float*, motion));
    float limit = m->body->radius * BOX_MOVE_FRACTION;
    float chunk = limit * BOX_MOVE_CHUNK;
    int32_t i, steps = 0;
    vec3 rest = { 0, 0, 0 }, dir = { 0, 0, 0 }, ahead;
    if (isfinite(len) && len > 0) {
        glm_vec3_scale(ECS_CONST_CAST(float*, motion), -1.0f / len, m->back);
    }

    if (!isfinite(len)) {
        len = 0;
    } else if (len <= limit * BOX_MOVE_STEPS) {
        steps = len > limit ? (int32_t)ceilf(len / limit) : 1;
        glm_vec3_scale(ECS_CONST_CAST(float*, motion), 1.0f / (float)steps, dir);
        glm_vec3_copy(ECS_CONST_CAST(float*, motion), ahead);
        box_move_cover(m, pos, ahead, len, m->body->radius + BOX_MOVE_MARGIN);
        len = 0;
    } else {
        glm_vec3_copy(ECS_CONST_CAST(float*, motion), rest);
    }

    for (i = 0; i < steps; i ++) {
        glm_vec3_add(pos, dir, pos);
        box_move_push(m, pos, NULL);
    }

    for (i = 0; i < BOX_MOVE_SWEEPS && len > BOX_MOVE_EPS; i ++) {
        float step, far;
        glm_vec3_scale(rest, 1.0f / len, dir);
        glm_vec3_negate_to(dir, m->back);
        far = box_move_covered(m, pos, dir);
        if (far < fminf(len, chunk)) {
            far = fminf(len, m->ahead);
            glm_vec3_scale(dir, far, ahead);
            box_move_cover(m, pos, ahead, fminf(far, chunk), 0);
            far = glm_vec3_norm(ahead);
        }

        far = fminf(far, len);
        step = fminf(fmaxf(limit, box_move_clearance(m, pos, dir, limit, far)), far);
        glm_vec3_muladds(dir, step, pos);
        glm_vec3_scale(dir, len - step, rest);
        box_move_push(m, pos, rest);
        len = glm_vec3_norm(rest);
    }
}

/** Get how far a position got from another along a way in the XZ plane.
 *
 * @param from The position the progress is measured from
 * @param to The position reached
 * @param way Unit direction in the XZ plane
 * @return The distance along the way, negative when the position is behind
 */
static float box_move_along(
    const vec3 from,
    const vec3 to,
    const vec3 way)
{
    return (to[0] - from[0]) * way[0] + (to[2] - from[2]) * way[2];
}

/** Lower the capsule straight down onto the first shape below it, by a distance at the most.
 *
 * The drop advances conservatively, so it lands on the edge of a ledge instead of sinking past
 * it in a step, where the push would take the edge for a wall and move the capsule off it.
 *
 * @param m The move, which keeps the contact of the landing
 * @param pos The feet, written in place
 * @param distance Distance the feet may come down
 */
static void box_move_drop(
    box_move_t *m,
    vec3 pos,
    float distance)
{
    vec3 down = { 0, -1, 0 };
    float left = distance;
    float gap = FLT_MAX;
    int32_t i;
    glm_vec3_negate_to(down, m->back);
    for (i = 0; i < BOX_MOVE_SWEEPS && left > 0 && gap > BOX_MOVE_SINK * 0.25f; i ++) {
        gap = fminf(box_move_clearance(m, pos, down, 0, left), left);
        pos[1] -= gap;
        left -= gap;
    }

    pos[1] -= fminf(left, BOX_MOVE_SINK);
    box_move_push(m, pos, NULL);
}

/** Find the highest floor below a height at a point.
 *
 * @param m The move
 * @param x X of the point
 * @param z Z of the point
 * @param top Height the search starts from
 * @param depth Distance below top the search reaches
 * @param floor Receives the height of the floor, written when it is higher
 */
static void box_move_floor_at(
    const box_move_t *m,
    float x,
    float z,
    float top,
    float depth,
    float *floor)
{
    const box_move_shape_t *s = ecs_vec_first_t(&m->shapes, box_move_shape_t);
    int32_t i, count = ecs_vec_count(&m->shapes);
    vec3 origin = { x, top, z };
    vec3 down = { 0, -1, 0 };
    for (i = 0; i < count; i ++) {
        bool inside = x >= s[i].min[0] && x <= s[i].max[0] &&
            z >= s[i].min[2] && z <= s[i].max[2];
        float t = 0;
        vec3 n;
        if (!inside || !box_collider_ray(&s[i].collider, origin, down, depth, &t, n)) {
            continue;
        }

        if (n[1] >= BOX_CONTROLLER_WALKABLE && top - t > *floor) {
            *floor = top - t;
        }
    }
}

/** Find the highest floor under the footprint of the body, between the feet and a height.
 *
 * As the walker of the original portal demo, the centre and four points on the rim, at
 * BOX_MOVE_RIM of the radius, search the floor straight down, so a body whose round bottom
 * rests on the edge of a tread shorter than itself still finds the tread.
 *
 * @param m The move
 * @param pos The feet
 * @param top Highest floor that counts
 * @return The height of the highest floor, the feet when there is none above them
 */
static float box_move_floor(
    const box_move_t *m,
    const vec3 pos,
    float top)
{
    static const float feet[BOX_MOVE_FEET][2] = {
        { 0, 0 }, { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }
    };
    float rim = m->body->radius * BOX_MOVE_RIM;
    float result = pos[1];
    float depth = top - pos[1];
    int32_t i;
    for (i = 0; i < BOX_MOVE_FEET && depth > BOX_MOVE_EPS; i ++) {
        float x = pos[0] + feet[i][0] * rim;
        float z = pos[2] + feet[i][1] * rim;
        box_move_floor_at(m, x, z, top, depth, &result);
    }

    return result;
}

/** Lift the feet onto the highest floor under the footprint when the capsule fits there.
 *
 * @param m The move
 * @param pos The feet, written when they are lifted
 * @param top Highest floor the feet are lifted onto
 */
static void box_move_lift(
    const box_move_t *m,
    vec3 pos,
    float top)
{
    float floor = box_move_floor(m, pos, top + BOX_MOVE_FIT);
    box_collider_contact_t contact;
    vec3 lifted, steep;
    glm_vec3_copy(pos, lifted);
    lifted[1] = floor;
    if (floor > pos[1] + BOX_MOVE_EPS &&
        box_move_deepest(m, lifted, &contact, steep, NULL) <= BOX_MOVE_FIT)
    {
        pos[1] = floor;
    }
}

/** Test whether a move touched a surface the body can stand on.
 *
 * @param m The move
 * @return true when one of the normals it keeps is walkable
 */
static bool box_move_floored(
    const box_move_t *m)
{
    bool result = false;
    int32_t i;
    for (i = 0; i < m->normal_count && !result; i ++) {
        result = m->normals[i][1] >= BOX_CONTROLLER_WALKABLE;
    }

    return result;
}

/** Try the horizontal part of a blocked move again on top of a ledge.
 *
 * The capsule rises by the step height, moves and comes down onto the first shape below it,
 * resting on the edge of a ledge too. The attempt wins when it lands further along the motion
 * than the blocked move got, never when a shape above pushed it back behind that.
 *
 * It then stands on the highest floor under its footprint within the step, as on a tread
 * shorter than itself. Left on the edge alone, after something above the ledge cut the move
 * short, it loses: a rail on a wall is too narrow to stand on, the body would slip off it.
 *
 * @param m The move, which keeps the contacts of the attempt that wins
 * @param start The feet before the move
 * @param motion The motion of the move
 * @param pos The feet after the blocked move, written when the step wins
 */
static void box_move_step(
    box_move_t *m,
    const vec3 start,
    const vec3 motion,
    vec3 pos)
{
    box_move_t attempt;
    vec3 up = { 0, m->body->step, 0 };
    vec3 flat = { motion[0], 0, motion[2] };
    vec3 at, way;
    bool cut, edge = false;
    float rest;
    glm_vec3_copy(ECS_CONST_CAST(float*, start), at);
    glm_vec3_normalize_to(flat, way);
    box_move_fork(m, &attempt);
    attempt.normal_count = 0;
    attempt.ground = attempt.wall = false;
    box_move_slide(&attempt, at, up);
    box_move_slide(&attempt, at, flat);
    cut = box_move_along(start, at, way) + BOX_MOVE_FIT < glm_vec3_norm(flat);
    attempt.ground = false;
    attempt.support = true;
    attempt.floor = start[1];
    box_move_drop(&attempt, at, at[1] - start[1] + BOX_MOVE_MARGIN);
    if (attempt.ground) {
        rest = at[1];
        box_move_lift(&attempt, at, start[1] + m->body->step);
        edge = at[1] == rest && !box_move_floored(&attempt);
    }

    if (attempt.ground && !(cut && edge) &&
        box_move_along(start, at, way) > box_move_along(start, pos, way) + BOX_MOVE_EPS)
    {
        m->normal_count = attempt.normal_count;
        ecs_os_memcpy_n(m->normals, attempt.normals, vec3, attempt.normal_count);
        m->ground = true;
        m->ground_shape = attempt.ground_shape;
        m->wall = attempt.wall;
        glm_vec3_copy(at, pos);
        box_move_take(m, &attempt);
    } else {
        box_move_fini(&attempt);
    }
}

/** Search the ground below the feet and put them on it when it is close enough.
 *
 * The feet come straight down as the drop of a step does, so a body walking off a ledge rolls
 * over its edge instead of sinking past it and being pushed off it sideways.
 *
 * @param m The move
 * @param pos The feet, written when ground was found
 */
static void box_move_probe(
    box_move_t *m,
    vec3 pos)
{
    box_move_t attempt;
    vec3 at;
    glm_vec3_copy(pos, at);
    box_move_fork(m, &attempt);
    attempt.ground = false;
    box_move_drop(&attempt, at, m->body->probe);
    if (attempt.ground) {
        box_move_take(m, &attempt);
        attempt.shapes = m->shapes;
        attempt.borrowed = m->borrowed;
        *m = attempt;
        glm_vec3_copy(at, pos);
    } else {
        box_move_fini(&attempt);
    }
}

/** Take out of a velocity what pushes into the surfaces a move touched.
 *
 * Clipping never speeds the body up along Y, so walking into a slope or an edge does not
 * launch it, and a surface the body stands on only stops the fall. An upright body clips
 * against a surface too steep to stand on as against a wall, so it does not stop the fall.
 *
 * @param m The move
 * @param velocity The velocity, written in place
 */
static void box_move_clip(
    const box_move_t *m,
    vec3 velocity)
{
    float rise = velocity[1] > 0 ? velocity[1] : 0;
    int32_t i;
    for (i = 0; i < m->normal_count; i ++) {
        vec3 n;
        float d, flat;
        glm_vec3_copy(ECS_CONST_CAST(float*, m->normals[i]), n);
        flat = sqrtf(n[0] * n[0] + n[2] * n[2]);
        if (m->body->upright && n[1] > 0 && n[1] < BOX_CONTROLLER_WALKABLE && flat > 0) {
            n[0] /= flat;
            n[1] = 0;
            n[2] /= flat;
        }

        d = glm_vec3_dot(velocity, n);
        if (n[1] >= BOX_CONTROLLER_WALKABLE) {
            velocity[1] = velocity[1] < 0 ? 0 : velocity[1];
        } else if (d < 0) {
            glm_vec3_muladds(n, -d, velocity);
        }
    }

    velocity[1] = velocity[1] > rise ? rise : velocity[1];
}

/** Find whether the feet are over a terrain whose heights below them are not resident yet, and
 * ask for them. Outside the extent of a terrain they are not waiting for it.
 *
 * A move holds such feet instead of letting them fall: when the heights arrive, they would be
 * under the surface of the terrain and stay there.
 *
 * @param m The move
 * @param feet The feet, relative to the origin of the move
 * @return Whether a terrain below the feet is not resident
 */
static bool box_move_wait(
    box_move_t *m,
    const vec3 feet)
{
    double r = (double)m->body->radius, o[3], x, z;
    bool result = false;
    int32_t i;
    for (i = 0; i < m->terrain_count; i ++) {
        const Terrain *t = ecs_get(m->world, m->terrain_ids[i], Terrain);
        if (!t) {
            continue;
        }

        box_terrain_origin(m->world, m->terrain_ids[i], o);
        x = m->origin[0] + (double)feet[0] - o[0];
        z = m->origin[2] + (double)feet[2] - o[2];
        if ((t->extent > 0 && (fabs(x) >= t->extent || fabs(z) >= t->extent)) ||
            box_terrain_resident(m->world, m->terrain_ids[i], x - r, z - r, x + r, z + r))
        {
            continue;
        }

        box_terrain_request(m->world, m->terrain_ids[i], x - r, z - r, x + r, z + r);
        result = true;
    }

    return result;
}

/** Find the steep surface a move touched that faces up the most.
 *
 * @param m The move
 * @param hit Receives whether the move touched a steep surface and its normal
 */
static void box_move_wall(
    const box_move_t *m,
    box_controller_hit_t *hit)
{
    int32_t i;
    for (i = 0; i < m->normal_count; i ++) {
        const float *n = m->normals[i];
        bool steep = n[1] >= 0 && n[1] < BOX_CONTROLLER_WALKABLE && (n[0] != 0 || n[2] != 0);
        if (steep && (!hit->steep || n[1] > hit->wall[1])) {
            hit->steep = true;
            glm_vec3_copy(ECS_CONST_CAST(float*, n), hit->wall);
        }
    }
}

bool box_controller_move(
    ecs_world_t *world,
    const box_controller_body_t *body,
    Position *feet,
    vec3 velocity,
    float dt,
    box_controller_hit_t *hit)
{
    dvec3 origin = { feet->x, feet->y, feet->z };
    vec3 start = { 0, 0, 0 };
    vec3 motion, pos;
    box_move_t m;
    bool result = false, wait = false;
    float slid = 0, stepped = 0;
    glm_vec3_scale(velocity, dt, motion);
    glm_vec3_add(start, motion, pos);
    if (hit) {
        ecs_os_zeromem(hit);
    }

    if (!isfinite(motion[0] + motion[1] + motion[2])) {
        glm_vec3_copy(start, pos);
        goto done;
    }

    if (body->radius <= 0) {
        goto done;
    }

    box_move_init(world, &m, body, origin, start, motion);
    wait = motion[1] < 0 && box_move_wait(&m, start);
    if (wait) {
        motion[1] = 0;
        velocity[1] = 0;
    }

    if (ecs_vec_count(&m.shapes) || m.terrain_count || glm_vec3_norm(motion) > body->radius *
        BOX_MOVE_FRACTION * BOX_MOVE_CHUNK)
    {
        glm_vec3_copy(start, pos);
        box_move_slide(&m, pos, motion);
        slid = pos[1];
        if (m.wall && body->step > 0 && (motion[0] != 0 || motion[2] != 0)) {
            box_move_step(&m, start, motion, pos);
        }

        stepped = pos[1];
        if (body->probe > 0 && motion[1] <= 0 && !m.ground && !wait) {
            box_move_probe(&m, pos);
        }

        box_move_clip(&m, velocity);
        if (hit) {
            hit->grounded = m.ground;
            hit->ground = m.ground ? m.ground_shape : 0;
            hit->blocked = m.normal_count > 0;
            hit->stepped = stepped - slid;
            hit->dropped = stepped - pos[1];
            box_move_wall(&m, hit);
        }
    }

    box_move_fini(&m);

done:
    if (glm_vec3_norm(pos) < BOX_MOVE_EPS) {
        glm_vec3_zero(pos);
    }

    result = pos[0] != 0 || pos[1] != 0 || pos[2] != 0;
    feet->x = origin[0] + (double)pos[0];
    feet->y = origin[1] + (double)pos[1];
    feet->z = origin[2] + (double)pos[2];

    return result;
}

/** Get the box a resting body can touch: its capsule grown by its step and probe heights.
 *
 * @param body The body
 * @param feet The bottom of the capsule
 * @param min Receives the minimum corner
 * @param max Receives the maximum corner
 */
static void box_move_rest_box(
    const box_controller_body_t *body,
    const Position *feet,
    vec3 min,
    vec3 max)
{
    float pad = body->radius + body->step + body->probe + BOX_MOVE_REST_PAD;
    min[0] = feet->x - pad;
    min[1] = feet->y - pad;
    min[2] = feet->z - pad;
    max[0] = feet->x + pad;
    max[1] = feet->y + body->height + pad;
    max[2] = feet->z + pad;
}

/** Whether a body still rests as its last move left it.
 *
 * @param world The world
 * @param rest The rest of the body
 * @param body The body
 * @param feet The bottom of the capsule
 * @param velocity Velocity of the body
 * @return true when a move would end as the last one did
 */
static bool box_move_rests(
    ecs_world_t *world,
    const ControllerRest *rest,
    const box_controller_body_t *body,
    const Position *feet,
    const vec3 velocity)
{
    vec3 min, max;
    bool result = rest->valid && velocity[0] == 0 && velocity[1] == 0 && velocity[2] == 0 &&
        feet->x == rest->feet.x && feet->y == rest->feet.y && feet->z == rest->feet.z &&
        body->entity == rest->body.entity && body->scene == rest->body.scene &&
        body->radius == rest->body.radius && body->height == rest->body.height &&
        body->step == rest->body.step && body->probe == rest->body.probe &&
        body->upright == rest->body.upright &&
        rest->terrain == box_terrain_revision(world) &&
        rest->spatial == box_spatial_static_revision(world, body->scene);
    if (result) {
        box_move_rest_box(body, feet, min, max);
        result = !box_spatial_movers_overlap_box(world, body->scene, min, max);
    }

    return result;
}

bool box_controller_move_rest(
    ecs_world_t *world,
    ControllerRest *rest,
    const box_controller_body_t *body,
    Position *feet,
    vec3 velocity,
    float dt,
    box_controller_hit_t *hit)
{
    bool still = velocity[0] == 0 && velocity[1] == 0 && velocity[2] == 0;
    bool result = false;
    if (box_controller_mover_used(world, body)) {
        rest->valid = false;
        result = box_controller_mover_move(world, body, feet, velocity, dt, &rest->hit);
        if (hit) {
            *hit = rest->hit;
        }

        goto done;
    }

    if (box_move_rests(world, rest, body, feet, velocity)) {
        if (hit) {
            *hit = rest->hit;
        }

        goto done;
    }

    ecs_os_zeromem(rest);
    rest->feet = *feet;
    rest->body = *body;
    rest->terrain = box_terrain_revision(world);
    rest->spatial = box_spatial_static_revision(world, body->scene);
    result = box_controller_move(world, body, feet, velocity, dt, &rest->hit);
    if (hit) {
        *hit = rest->hit;
    }

    rest->valid = still && !result && velocity[0] == 0 && velocity[1] == 0 && velocity[2] == 0;

done:
    return result;
}

bool box_controller_ground_below_rest(
    ecs_world_t *world,
    ControllerRest *rest,
    const box_controller_body_t *body,
    const Position *feet)
{
    bool result;
    if (box_controller_mover_used(world, body)) {
        result = box_controller_mover_ground_below(world, body, feet);
    } else if (rest->valid && rest->below_known) {
        result = rest->below;
    } else {
        result = box_controller_ground_below(world, body, feet);
        rest->below = result;
        rest->below_known = rest->valid;
    }

    return result;
}

bool box_controller_fits(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet)
{
    dvec3 origin = { feet->x, feet->y, feet->z };
    vec3 pos = { 0, 0, 0 };
    vec3 still = { 0, 0, 0 };
    box_collider_contact_t contact;
    box_move_t m;
    vec3 steep;
    bool result = true;
    if (box_controller_mover_used(world, body)) {
        result = box_controller_mover_fits(world, body, feet);
    } else if (body->radius > 0) {
        box_move_init(world, &m, body, origin, pos, still);
        result = box_move_deepest(&m, pos, &contact, steep, NULL) <= BOX_MOVE_FIT;
        box_move_fini(&m);
    }

    return result;
}

/** Accept a shape a ground ray hit when the ray hits its collider.
 *
 * @param ctx The body
 * @param e The shape
 * @param distance Distance at which the ray enters the bounds, moved to the collider
 * @return true when the ray hits the collider
 */
static bool box_move_ground_filter(
    void *ctx,
    ecs_entity_t e,
    float *distance)
{
    const box_move_ray_t *r = ctx;
    box_spatial_shape_t shape;
    vec3 down = { 0, -1, 0 };

    return box_spatial_shape_of(r->world, e, &shape) &&
        (!shape.owner || shape.owner != r->body->entity) &&
        box_collider_solid(r->world, e) &&
        box_collider_cast(r->world, e, r->feet, r->origin, down, FLT_MAX, distance, NULL);
}

/** A terrain of the scene of the body has ground under its feet, no higher than the origin of
 * the ray of box_controller_ground_shape.
 *
 * @param world The world
 * @param body The body
 * @param feet Position of the feet of the body
 * @return true when a terrain has ground under the feet
 */
static bool box_move_terrain_below(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet)
{
    ecs_entity_t terrains[BOX_MOVE_TERRAINS];
    box_sector_scope_t sector;
    bool below = false;
    int32_t i, count = 0;

    box_move_sector_find(world, body, &feet->x, &sector);

    if (body->radius > 0) {
        count = box_move_terrains(world, body, &sector, terrains);
    }

    for (i = 0; i < count && !below; i ++) {
        double y = 0;

        below = box_terrain_ground(world, terrains[i], feet->x, feet->z, &y, NULL) &&
            y <= feet->y + body->radius;
    }

    return below;
}

bool box_controller_ground_below(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet)
{
    return box_move_terrain_below(world, body, feet) ||
        box_controller_ground_shape(world, body, feet) != 0;
}

ecs_entity_t box_controller_ground_shape(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet)
{
    box_spatial_hit_t hit = { 0 };
    box_move_ray_t ctx = {
        .world = world,
        .scratch = ecs_singleton_get_mut(world, ControllerScratch),
        .body = body,
        .feet = { feet->x, feet->y, feet->z },
        .origin = { 0, body->radius, 0 }
    };
    box_spatial_ray_t ray = {
        .scene = body->scene,
        .origin = { (float)feet->x, (float)(feet->y + body->radius), (float)feet->z },
        .dir = { 0, -1, 0 },
        .filter = box_move_ground_filter,
        .ctx = &ctx,
        .shapes = true
    };

    box_move_sector_find(world, body, &feet->x, &ray.sector);

    bool found = body->radius > 0 && box_spatial_ray(world, &ray, &hit);

    return found ? hit.entity : 0;
}
