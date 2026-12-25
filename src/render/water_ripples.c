/**
 * @file render/water_ripples.c
 * @brief The fields of WaterRipples on the main thread: the water frame each field lives in, its
 * window, its fixed steps and the RippleSource entities and ripple_at disturbances it applies,
 * appended to the packet for the backend (gpu_ripples.c).
 *
 * The water frame integrates the WaterFlow of the Water of the field in double precision, and
 * the window follows its entity by whole cells of it. Each frame the Water shapes with a
 * WaterFlow over the window give the rectangles the backend takes the velocity of each cell from.
 *
 * A RippleSource pushes the water and lays down foam by its speed relative to the local flow at
 * its position (box_render_ripples_flow_at), from the change of its world position. Frames,
 * windows and sources are world positions; the records are relative to the render origin.
 */

#include "render.h"
#include "packet_water.h"
#include "water.h"
#include "../geometry/mesh_cache.h"
#include "portal_lights.h"
#include <math.h>
#include <stdlib.h>

/** Private component of a WaterRipples with the state of its field between frames, added with
 * it */
typedef struct RenderRippleField {
    double frame[2];        /**< World XZ offset of the water frame, the integral of WaterFlow */
    double accumulator;     /**< Seconds not stepped yet */
    int64_t origin[2];      /**< Cell of the corner of the window in the water frame */
    int32_t resolution;     /**< Cells per side */
    float cell;             /**< World units of a cell */
    int64_t seen;           /**< Extract frame that saw it last, 0 for none */
} RenderRippleField;

static ECS_COMPONENT_DECLARE(RenderRippleField);

/** Private component of a RippleSource with its motion between frames, added with it */
typedef struct RenderRippleMover {
    double position[3];     /**< Absolute world position at the end of the frame it was seen
                             *   last */
    float velocity[3];      /**< World velocity of that frame */
    int64_t seen;           /**< Extract frame that saw it last, 0 for none */
} RenderRippleMover;

static ECS_COMPONENT_DECLARE(RenderRippleMover);

/** A RippleSource of this frame */
typedef struct box_ripple_entry_t {
    ecs_entity_t entity;    /**< The source */
    ecs_entity_t scene;     /**< Scene root of the source, 0 for the default scene */
    double from[3];         /**< Absolute world position at the start of the frame */
    double to[3];           /**< Absolute world position at the end of the frame */
    float velocity[3];      /**< World velocity */
    float axis[2];          /**< Its X axis in world XZ, normalized */
    float extents[2];       /**< World units of its half size along its X and Z */
    float strength;         /**< RippleSource.strength, 0 when not finite */
    float foam;             /**< RippleSource.foam, 0 when not finite */
} box_ripple_entry_t;

/** A flowing Water shape that overlaps the window of a field this frame */
typedef struct box_ripple_candidate_t {
    ecs_entity_t entity;    /**< The Water shape */
    double distance;        /**< World units from the center of the window to its rectangle */
    double center[2];       /**< World XZ of the center of its rectangle */
    float axis[2];          /**< First axis of its rectangle in world XZ, normalized */
    float extents[2];       /**< World units of the half size of its rectangle */
    float velocity[2];      /**< Its WaterFlow velocity */
} box_ripple_candidate_t;

/** The state of the ripple extract */
typedef struct box_render_ripples_state_t {
    ecs_query_t *fields;    /**< WaterRipples with Water, their transform, scene and record */
    ecs_query_t *sources;   /**< RippleSource with a transform, scene and record */
    ecs_query_t *flows;     /**< Water shapes with WaterFlow, their transform and scene */
    ecs_vec_t entries;      /**< box_ripple_entry_t, the sources of this frame */
    ecs_vec_t scenes;       /**< ecs_entity_t, scratch: the scenes that have a field this frame */
    ecs_vec_t keep;         /**< box_material_ripple_t, scratch: the disturbances that wait */
    ecs_vec_t candidates;   /**< box_ripple_candidate_t, scratch: the flowing Water of a field */
    double origin[3];       /**< Render origin of this frame */
    int64_t frame;          /**< Frames extracted */
    bool warned;            /**< A scene with more than one field was reported */
} box_render_ripples_state_t;

/** Singleton that owns the state of the water ripple extract */
typedef struct RenderRipples {
    box_render_ripples_state_t *state; /**< The state */
} RenderRipples;

static ECS_COMPONENT_DECLARE(RenderRipples);

int32_t box_render_ripples_resolution(
    int32_t resolution)
{
    int32_t result = BOX_MATERIAL_RIPPLES_RESOLUTION_MIN;
    while (result < BOX_MATERIAL_RIPPLES_RESOLUTION_MAX &&
        (int64_t)resolution * 4 >= (int64_t)result * 6)
    {
        result *= 2;
    }

    return result;
}

void box_render_ripples_window(
    double x,
    double z,
    double cell,
    int32_t resolution,
    int64_t *out)
{
    double cx = cell > 0.0 && isfinite(x) ? floor(x / cell) : 0.0;
    double cz = cell > 0.0 && isfinite(z) ? floor(z / cell) : 0.0;
    out[0] = (int64_t)cx - resolution / 2;
    out[1] = (int64_t)cz - resolution / 2;
}

float box_render_ripples_relative(
    const float *velocity,
    const WaterFlow *flow,
    float *out)
{
    float fx = 0.0f, fz = 0.0f, result;
    if (flow && isfinite(flow->velocity[0]) && isfinite(flow->velocity[1])) {
        fx = flow->velocity[0];
        fz = flow->velocity[1];
    }

    out[0] = isfinite(velocity[0]) ? velocity[0] - fx : 0.0f;
    out[1] = isfinite(velocity[1]) ? velocity[1] - fz : 0.0f;
    result = sqrtf(out[0] * out[0] + out[1] * out[1]);
    if (!(result >= BOX_RENDER_RIPPLE_SPEED_MIN)) {
        result = 0.0f;
    }

    return result;
}

/** Rise smoothly from 0 to 1 over a distance.
 *
 * @param d Distance inside an edge
 * @param fade Distance of the rise, 0 or less for none
 * @return smoothstep(0, fade, d)
 */
static float box_ripples_smooth(
    float d,
    float fade)
{
    float result = 1.0f;
    if (fade > 0.0f) {
        float t = glm_clamp(d / fade, 0.0f, 1.0f);
        result = t * t * (3.0f - 2.0f * t);
    }

    return result;
}

float box_render_ripples_flow_weight(
    const box_render_ripple_flow_t *flow,
    float fade,
    const float *point)
{
    float result = 0.0f;
    float dx = point[0] - flow->center[0], dz = point[1] - flow->center[1];
    float lx = dx * flow->axis[0] + dz * flow->axis[1];
    float lz = dx * -flow->axis[1] + dz * flow->axis[0];
    float ix = flow->extents[0] - fabsf(lx), iz = flow->extents[1] - fabsf(lz);
    if (ix > 0.0f && iz > 0.0f) {
        result = box_ripples_smooth(ix, fade) * box_ripples_smooth(iz, fade);
    }

    return result;
}

float box_render_ripples_flow_at(
    const box_render_ripple_flow_t *flows,
    int32_t count,
    float fade,
    const float *frame,
    const float *point,
    float *out)
{
    float weight = 0.0f, sx = 0.0f, sz = 0.0f;
    int32_t i;
    for (i = 0; i < count; i ++) {
        float w = box_render_ripples_flow_weight(&flows[i], fade, point);
        if (w > 0.0f) {
            weight += w;
            sx += w * (flows[i].velocity[0] - frame[0]);
            sz += w * (flows[i].velocity[1] - frame[1]);
        }
    }

    out[0] = frame[0] + (weight > 0.0f ? sx / weight : 0.0f);
    out[1] = frame[1] + (weight > 0.0f ? sz / weight : 0.0f);

    return weight;
}

float box_render_ripples_wave(
    const WaterRipples *ripples,
    float cell,
    float *courant2,
    float *keep)
{
    double step = BOX_RENDER_RIPPLE_STEP;
    double speed = isfinite(ripples->wave_speed) && ripples->wave_speed > 0.0f
        ? ripples->wave_speed : 0.0;
    double most = cell > 0.0f ? (double)BOX_RENDER_RIPPLE_COURANT * cell / step : 0.0;
    double damping = isfinite(ripples->damping)
        ? glm_clamp(ripples->damping, 0.0f, 1.0f) : 0.0;
    double courant;
    if (speed > most) {
        speed = most;
    }

    courant = cell > 0.0f ? speed * step / cell : 0.0;
    *courant2 = (float)(courant * courant);
    *keep = damping >= 1.0 ? 0.0f : (float)pow(1.0 - damping, step);

    return (float)speed;
}

void box_render_ripples_foam(
    const WaterRipples *ripples,
    float cell,
    float *spread,
    float *keep,
    float *crest)
{
    double step = BOX_RENDER_RIPPLE_STEP;
    double diffusion = isfinite(ripples->foam_spread) && ripples->foam_spread > 0.0f
        ? ripples->foam_spread : 0.0;
    double decay = isfinite(ripples->foam_decay)
        ? glm_clamp(ripples->foam_decay, 0.0f, 1.0f) : 0.0;
    double share = cell > 0.0f ? diffusion * step / ((double)cell * cell) : 0.0;
    if (share > BOX_RENDER_RIPPLE_FOAM_SPREAD_MAX) {
        share = BOX_RENDER_RIPPLE_FOAM_SPREAD_MAX;
    }

    *spread = (float)share;
    *keep = decay >= 1.0 ? 0.0f : (float)pow(1.0 - decay, step);
    *crest = isfinite(ripples->crest_foam) && ripples->crest_foam > 0.0f
        ? (float)(ripples->crest_foam * step) : 0.0f;
}

/** Get the state of the ripple extract of a world.
 *
 * @param world The world
 * @return The state, NULL before box.render was imported
 */
static box_render_ripples_state_t* box_ripples_state(
    const ecs_world_t *world)
{
    return box_state(world, RenderRipples);
}

/** Collect the RippleSource entities of the frame and update their velocities; the ones that
 * were not seen in the previous frame start still. A source that got RippleSource before the
 * module gets its record at the end of the extract.
 *
 * @param world The world
 * @param stage The stage of the extract
 * @param l The state
 * @param delta Seconds of the frame
 */
static void box_ripples_sources(
    ecs_world_t *world,
    ecs_world_t *stage,
    box_render_ripples_state_t *l,
    double delta)
{
    ecs_vec_clear(&l->entries);
    ecs_iter_t it = ecs_query_iter(world, l->sources);
    while (ecs_query_next(&it)) {
        const RippleSource *sources = ecs_field(&it, RippleSource, 0);
        const WorldTransform *transforms = ecs_field(&it, WorldTransform, 1);
        RenderRippleMover *movers = ecs_field(&it, RenderRippleMover, 3);
        bool spread = box_transform_spread(world, it.table);
        int32_t i, k;
        for (i = 0; i < it.count; i ++) {
            WorldTransform buf;
            const WorldTransform *t = spread
                ? box_transform_spread_world(world, it.entities[i], &buf)
                : &transforms[i];
            const RippleSource *src = &sources[i];
            if (!t) {
                continue;
            }

            RenderRippleMover scratch = {0};
            RenderRippleMover *m = movers ? &movers[i] : &scratch;
            bool known = m->seen && m->seen == l->frame - 1;
            if (!movers) {
                ecs_add(stage, it.entities[i], RenderRippleMover);
            }

            box_ripple_entry_t *e = ecs_vec_append_t(NULL, &l->entries, box_ripple_entry_t);
            ecs_os_memset_t(e, 0, box_ripple_entry_t);
            e->entity = it.entities[i];
            e->scene = box_view_scene_field(&it, 2, i);
            for (k = 0; k < 3; k ++) {
                e->to[k] = t->position[k];
                e->from[k] = known ? m->position[k] : e->to[k];
                m->velocity[k] = known && delta > 0.0
                    ? (float)((e->to[k] - e->from[k]) / delta) : 0.0f;
                m->position[k] = e->to[k];
                e->velocity[k] = m->velocity[k];
            }

            m->seen = l->frame;
            float ax = t->basis[0][0], az = t->basis[0][2];
            float len = sqrtf(ax * ax + az * az);
            if (!(len > 1e-6f) || !isfinite(len)) {
                ax = 1.0f;
                az = 0.0f;
            } else {
                ax /= len;
                az /= len;
            }

            e->axis[0] = ax;
            e->axis[1] = az;
            float sx = glm_vec3_norm(ECS_CONST_CAST(float*, t->basis[0]));
            float sz = glm_vec3_norm(ECS_CONST_CAST(float*, t->basis[2]));
            e->extents[0] = isfinite(src->extents[0]) && isfinite(sx)
                ? fabsf(src->extents[0]) * sx : 0.0f;
            e->extents[1] = isfinite(src->extents[1]) && isfinite(sz)
                ? fabsf(src->extents[1]) * sz : 0.0f;
            e->strength = isfinite(src->strength) ? src->strength : 0.0f;
            e->foam = isfinite(src->foam) ? src->foam : 0.0f;
        }
    }
}

/** Check whether a source of a field overlaps its window at some time of the frame.
 *
 * @param s The source, in cells of the window
 * @param resolution Cells per side
 * @return Whether its ellipse may touch a cell of the window
 */
static bool box_ripples_overlaps(
    const box_render_ripple_source_t *s,
    int32_t resolution)
{
    float r = glm_max(s->extents[0], s->extents[1]) + 1.0f;
    float lo_x = glm_min(s->from[0], s->to[0]) - r, hi_x = glm_max(s->from[0], s->to[0]) + r;
    float lo_z = glm_min(s->from[1], s->to[1]) - r, hi_z = glm_max(s->from[1], s->to[1]) + r;

    return hi_x >= 0.0f && hi_z >= 0.0f && lo_x <= (float)resolution &&
        lo_z <= (float)resolution;
}

/** Get the oriented XZ rectangle of a shape: the box of the local bounds of its mesh or surface
 * placed by its world transform, seen from above. Its first axis is the axis of the box that is
 * longest in XZ, the rectangle holds the box.
 *
 * @param cache The mesh cache
 * @param shape The shape
 * @param surface The surface of the shape, NULL for none
 * @param t Its world transform, NULL for none
 * @param out Receives the center, axis and extents of the rectangle, world units
 * @param center Receives the world XZ of its center
 * @param y Receives the world Y of the center of the box
 * @return false for a shape without a mesh or with no area from above
 */
static bool box_ripples_flow_rect(
    const box_mesh_cache_t *cache,
    const ShapeMesh *shape,
    const ShapeSurface *surface,
    const WorldTransform *t,
    box_ripple_candidate_t *out,
    float *y)
{
    const box_mesh_t *mesh = shape->mesh ? box_mesh_cache_get(cache, shape->mesh) : NULL;
    bool result = false;
    float half[3][2], best = 0.0f;
    mat3 identity = GLM_MAT3_IDENTITY_INIT;
    const vec3 *m = t ? t->basis : identity;
    int32_t k, primary = -1;
    if (!mesh || !mesh->vertex_count) {
        goto done;
    }

    bool bounded = surface && surface->surface.p[0][0];
    const float *lo = bounded ? surface->min : mesh->min;
    const float *hi = bounded ? surface->max : mesh->max;
    double center[3] = { 0, 0, 0 };
    if (t) {
        box_dvec3_copy(t->position, center);
    }

    for (k = 0; k < 3; k ++) {
        float local = (lo[k] + hi[k]) * 0.5f * shape->scale[k];
        float size = fabsf((hi[k] - lo[k]) * 0.5f * shape->scale[k]);
        center[0] += (double)m[k][0] * local;
        center[1] += (double)m[k][1] * local;
        center[2] += (double)m[k][2] * local;
        half[k][0] = m[k][0] * size;
        half[k][1] = m[k][2] * size;
        float len = sqrtf(half[k][0] * half[k][0] + half[k][1] * half[k][1]);
        if (len > best) {
            best = len;
            primary = k;
        }
    }

    if (primary < 0 || !(best > 1e-6f) || !isfinite(best) || !isfinite(center[0]) ||
        !isfinite(center[1]) || !isfinite(center[2]))
    {
        goto done;
    }

    out->axis[0] = half[primary][0] / best;
    out->axis[1] = half[primary][1] / best;
    out->extents[0] = out->extents[1] = 0.0f;
    for (k = 0; k < 3; k ++) {
        out->extents[0] += fabsf(half[k][0] * out->axis[0] + half[k][1] * out->axis[1]);
        out->extents[1] += fabsf(-half[k][0] * out->axis[1] + half[k][1] * out->axis[0]);
    }

    out->center[0] = center[0];
    out->center[1] = center[2];
    *y = (float)center[1];
    result = out->extents[1] > 1e-6f;

done:
    return result;
}

/** Check whether a rectangle overlaps the square window of a field and get its distance from the
 * center of the window (separating axes).
 *
 * @param c The rectangle, world units
 * @param x World X of the center of the window
 * @param z World Z of the center of the window
 * @param half World units of the half size of the window
 * @param distance Receives the world units from the center of the window to the rectangle, 0
 * inside it
 * @return Whether the two overlap
 */
static bool box_ripples_flow_overlaps(
    const box_ripple_candidate_t *c,
    double x,
    double z,
    double half,
    double *distance)
{
    double dx = c->center[0] - x, dz = c->center[1] - z;
    double ax = c->axis[0], az = c->axis[1], ex = c->extents[0], ez = c->extents[1];
    double lx = dx * ax + dz * az, lz = -dx * az + dz * ax;
    double qx = fabs(lx) - ex, qz = fabs(lz) - ez;
    qx = qx > 0.0 ? qx : 0.0;
    qz = qz > 0.0 ? qz : 0.0;
    *distance = sqrt(qx * qx + qz * qz);

    return fabs(dx) < half + ex * fabs(ax) + ez * fabs(az) &&
        fabs(dz) < half + ex * fabs(az) + ez * fabs(ax) &&
        fabs(lx) < ex + half * (fabs(ax) + fabs(az)) &&
        fabs(lz) < ez + half * (fabs(ax) + fabs(az));
}

/** Order flowing Water by their distance from the center of the window, then by entity.
 *
 * @param a The first candidate
 * @param b The second candidate
 * @return Their order
 */
static int box_ripples_candidate_compare(
    const void *a,
    const void *b)
{
    const box_ripple_candidate_t *ca = a, *cb = b;
    int result = (ca->distance > cb->distance) - (ca->distance < cb->distance);
    if (!result) {
        result = (ca->entity > cb->entity) - (ca->entity < cb->entity);
    }

    return result;
}

/** Append the rectangles of the Water shapes with a WaterFlow that overlap the window of a field,
 * are in the place of its sector and within BOX_RENDER_RIPPLE_PLANE_TOLERANCE of the height of its
 * Water, BOX_RENDER_RIPPLE_FLOWS at most, the nearest to the center of the window first.
 *
 * @param world The world
 * @param p The packet
 * @param l The state
 * @param rec The record of the field, whose rectangles are appended
 * @param sector Sector of its Water, -1 without sectors
 * @param f The field
 */
static void box_ripples_push_flows(
    ecs_world_t *world,
    box_render_packet_t *p,
    box_render_ripples_state_t *l,
    box_render_water_ripples_t *rec,
    int32_t sector,
    const RenderRippleField *f)
{
    const box_mesh_cache_t *cache = box_mesh_cache_of(world);
    double cell = f->cell, half = (double)f->resolution * cell * 0.5;
    double corner[2] = {
        (double)f->origin[0] * cell + f->frame[0],
        (double)f->origin[1] * cell + f->frame[1]
    };
    int32_t i, count;
    ecs_vec_clear(&l->candidates);
    rec->flow_first = ecs_vec_count(&p->ripple_flows);
    rec->flow_count = 0;
    rec->flowing = false;
    ecs_iter_t it = ecs_query_iter(world, l->flows);
    while (ecs_query_next(&it)) {
        const WaterFlow *flows = ecs_field(&it, WaterFlow, 1);
        const ShapeMesh *shapes = ecs_field(&it, ShapeMesh, 2);
        const WorldTransform *transforms = ecs_field(&it, WorldTransform, 3);
        const ShapeSurface *surfaces = ecs_field(&it, ShapeSurface, 5);
        bool spread = box_transform_spread(world, it.table);
        bool flow_self = ecs_field_is_self(&it, 1), shape_self = ecs_field_is_self(&it, 2);
        bool surface_self = ecs_field_is_self(&it, 5);
        for (i = 0; cache && i < it.count; i ++) {
            const WaterFlow *flow = flow_self ? &flows[i] : flows;
            const ShapeMesh *shape = shape_self ? &shapes[i] : shapes;
            const ShapeSurface *surface = surfaces && surface_self ? &surfaces[i] : surfaces;
            box_ripple_candidate_t c;
            float y;
            if (box_view_scene_field(&it, 4, i) != rec->scene ||
                !isfinite(flow->velocity[0]) || !isfinite(flow->velocity[1]))
            {
                continue;
            }

            WorldTransform buf;
            const WorldTransform *t = spread
                ? box_transform_spread_world(world, it.entities[i], &buf)
                : transforms ? &transforms[i] : NULL;
            ecs_os_memset_t(&c, 0, box_ripple_candidate_t);
            if (!box_ripples_flow_rect(cache, shape, surface, t, &c, &y) ||
                !(fabsf(y - rec->height) <= BOX_RENDER_RIPPLE_PLANE_TOLERANCE) ||
                !box_ripples_flow_overlaps(&c, corner[0] + half, corner[1] + half, half,
                    &c.distance) ||
                !box_portal_place_admits(world, rec->scene, sector, it.entities[i]))
            {
                continue;
            }

            c.entity = it.entities[i];
            c.velocity[0] = flow->velocity[0];
            c.velocity[1] = flow->velocity[1];
            *ecs_vec_append_t(NULL, &l->candidates, box_ripple_candidate_t) = c;
        }
    }

    count = ecs_vec_count(&l->candidates);
    box_ripple_candidate_t *candidates = ecs_vec_first_t(&l->candidates, box_ripple_candidate_t);
    if (count > 1) {
        qsort(candidates, (size_t)count, sizeof(box_ripple_candidate_t),
            box_ripples_candidate_compare);
    }

    count = count < BOX_RENDER_RIPPLE_FLOWS ? count : BOX_RENDER_RIPPLE_FLOWS;
    for (i = 0; i < count; i ++) {
        const box_ripple_candidate_t *c = &candidates[i];
        box_render_ripple_flow_t *r = ecs_vec_append_t(
            NULL, &p->ripple_flows, box_render_ripple_flow_t);
        r->center[0] = (float)((c->center[0] - corner[0]) / cell);
        r->center[1] = (float)((c->center[1] - corner[1]) / cell);
        r->axis[0] = c->axis[0];
        r->axis[1] = c->axis[1];
        r->extents[0] = (float)(c->extents[0] / cell);
        r->extents[1] = (float)(c->extents[1] / cell);
        r->velocity[0] = c->velocity[0];
        r->velocity[1] = c->velocity[1];
        if (r->velocity[0] != rec->velocity[0] || r->velocity[1] != rec->velocity[1]) {
            rec->flowing = true;
        }
    }

    rec->flow_count = count;
}

/** Append the RippleSource entities of the scene of a field that overlap its window, are in the
 * place of the sector of its Water and move relative to the local flow of its water
 * (box_render_ripples_flow_at at their position at the end of the frame), with a strength or foam.
 *
 * @param world The world
 * @param p The packet
 * @param l The state
 * @param rec The record of the field, whose sources are appended
 * @param sector Sector of its Water, -1 without sectors
 * @param from_frame Water frame offset at the start of the frame
 * @param f The field
 */
static void box_ripples_push_sources(
    ecs_world_t *world,
    box_render_packet_t *p,
    const box_render_ripples_state_t *l,
    box_render_water_ripples_t *rec,
    int32_t sector,
    const double *from_frame,
    const RenderRippleField *f)
{
    const box_ripple_entry_t *entries = ecs_vec_first_t(&l->entries, box_ripple_entry_t);
    const box_render_ripple_flow_t *flows = rec->flow_count ? ecs_vec_get_t(
        &p->ripple_flows, box_render_ripple_flow_t, rec->flow_first) : NULL;
    int32_t i, count = ecs_vec_count(&l->entries), pushed = 0;
    double cell = f->cell;
    float fade = BOX_RENDER_RIPPLE_FLOW_FADE / f->cell;
    for (i = 0; i < count && pushed < BOX_RENDER_RIPPLE_SOURCES; i ++) {
        const box_ripple_entry_t *e = &entries[i];
        float velocity[2] = { e->velocity[0], e->velocity[2] }, relative[2], local[2];
        box_render_ripple_source_t s;
        if (e->scene != rec->scene || (e->strength == 0.0f && e->foam == 0.0f)) {
            continue;
        }

        ecs_os_memset_t(&s, 0, box_render_ripple_source_t);
        s.from[0] = (float)((e->from[0] - from_frame[0]) / cell - (double)f->origin[0]);
        s.from[1] = (float)((e->from[2] - from_frame[1]) / cell - (double)f->origin[1]);
        s.to[0] = (float)((e->to[0] - f->frame[0]) / cell - (double)f->origin[0]);
        s.to[1] = (float)((e->to[2] - f->frame[1]) / cell - (double)f->origin[1]);
        box_render_ripples_flow_at(flows, rec->flow_count, fade, rec->velocity, s.to, local);
        WaterFlow water = { .velocity = { local[0], local[1] } };
        float speed = box_render_ripples_relative(velocity, &water, relative);
        if (speed <= 0.0f || !(e->extents[0] > 0.0f) || !(e->extents[1] > 0.0f)) {
            continue;
        }

        s.extents[0] = (float)(e->extents[0] / cell);
        s.extents[1] = (float)(e->extents[1] / cell);
        s.axis[0] = e->axis[0];
        s.axis[1] = e->axis[1];
        s.amount = (float)(-(double)e->strength * BOX_RENDER_RIPPLE_PUSH * speed *
            BOX_RENDER_RIPPLE_STEP);
        s.foam = (float)((double)e->foam * BOX_RENDER_RIPPLE_FOAM_PUSH * speed *
            BOX_RENDER_RIPPLE_STEP);
        if (!box_ripples_overlaps(&s, (int32_t)rec->resolution) ||
            !box_portal_place_admits(world, rec->scene, sector, e->entity))
        {
            continue;
        }

        *ecs_vec_append_t(NULL, &p->ripple_sources, box_render_ripple_source_t) = s;
        rec->source_count ++;
        pushed ++;
    }
}

/** Append the queued ripple_at and foam_at disturbances of the Water of a field that steps this
 * frame, and mark the ones it took.
 *
 * @param p The packet
 * @param l The state
 * @param queue The queue, box_material_ripple_t
 * @param taken One flag per entry of the queue, set for the ones applied
 * @param rec The record of the field
 * @param f The field
 */
static void box_ripples_push_impulses(
    box_render_packet_t *p,
    const box_render_ripples_state_t *l,
    const ecs_vec_t *queue,
    bool *taken,
    box_render_water_ripples_t *rec,
    const RenderRippleField *f)
{
    int32_t i, count = queue ? ecs_vec_count(queue) : 0, pushed = 0;
    double cell = f->cell;
    for (i = 0; i < count && pushed < BOX_RENDER_RIPPLE_IMPULSES; i ++) {
        const box_material_ripple_t *r = ecs_vec_get_t(queue, box_material_ripple_t, i);
        box_render_ripple_source_t s;
        if (r->water != rec->water || taken[i]) {
            continue;
        }

        taken[i] = true;
        ecs_os_memset_t(&s, 0, box_render_ripple_source_t);
        s.to[0] = s.from[0] = (float)((r->position[0] - f->frame[0]) / cell -
            (double)f->origin[0]);
        s.to[1] = s.from[1] = (float)((r->position[2] - f->frame[1]) / cell -
            (double)f->origin[1]);
        s.extents[0] = s.extents[1] = (float)((double)r->radius / cell);
        s.axis[0] = 1.0f;
        s.amount = -r->strength;
        s.foam = r->foam;
        s.once = 1;
        pushed ++;
        if (!box_ripples_overlaps(&s, (int32_t)rec->resolution)) {
            continue;
        }

        *ecs_vec_append_t(NULL, &p->ripple_sources, box_render_ripple_source_t) = s;
        rec->source_count ++;
    }
}

/** Check whether a scene already has a field this frame, and remember it.
 *
 * @param l The state
 * @param scene The scene root
 * @return Whether it had one
 */
static bool box_ripples_scene_taken(
    box_render_ripples_state_t *l,
    ecs_entity_t scene)
{
    bool result = false;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&l->scenes) && !result; i ++) {
        result = *ecs_vec_get_t(&l->scenes, ecs_entity_t, i) == scene;
    }

    if (!result) {
        *ecs_vec_append_t(NULL, &l->scenes, ecs_entity_t) = scene;
    }

    return result;
}

/** Step the water frame of a field, place its window and append its record and sources.
 *
 * @param world The world
 * @param p The packet
 * @param l The state
 * @param f The field of the Water entity
 * @param water The Water entity
 * @param ripples Its WaterRipples
 * @param t Its world transform, NULL for none
 * @param scene Its scene root
 * @param queue The ripple_at queue, NULL for none
 * @param taken One flag per entry of the queue
 */
static void box_ripples_field(
    ecs_world_t *world,
    box_render_packet_t *p,
    box_render_ripples_state_t *l,
    RenderRippleField *f,
    ecs_entity_t water,
    const WaterRipples *ripples,
    const WorldTransform *t,
    ecs_entity_t scene,
    const ecs_vec_t *queue,
    bool *taken)
{
    double delta = isfinite(p->effect_delta) && p->effect_delta > 0.0f ?
        (double)p->effect_delta : 0.0;
    int32_t resolution = box_render_ripples_resolution(ripples->resolution), k;
    float cell = ripples->size / (float)resolution;
    if (f->seen != l->frame - 1) {
        ecs_os_memset_t(f, 0, RenderRippleField);
    }

    bool reset = !f->seen || f->resolution != resolution || f->cell != cell;
    f->resolution = resolution;
    f->cell = cell;
    f->seen = l->frame;

    const WaterFlow *flow = ecs_get(world, water, WaterFlow);
    double from_frame[2] = { f->frame[0], f->frame[1] };
    if (flow && isfinite(flow->velocity[0]) && isfinite(flow->velocity[1])) {
        f->frame[0] += (double)flow->velocity[0] * delta;
        f->frame[1] += (double)flow->velocity[1] * delta;
    }

    uint32_t steps = 0;
    f->accumulator += delta;
    while (steps < BOX_RENDER_RIPPLE_SUBSTEPS &&
        f->accumulator >= BOX_RENDER_RIPPLE_STEP * (1.0 - 1e-4))
    {
        f->accumulator -= BOX_RENDER_RIPPLE_STEP;
        steps ++;
    }

    if (f->accumulator >= BOX_RENDER_RIPPLE_STEP) {
        f->accumulator = 0.0;
    }

    WorldTransform buf;
    const WorldTransform *center = t;
    if (ripples->follow && ecs_is_alive(world, ripples->follow)) {
        const WorldTransform *ft = box_transform_world(world, ripples->follow, &buf);
        center = ft ? ft : center;
    }

    double cx = center ? center->position[0] : 0.0;
    double cz = center ? center->position[2] : 0.0;
    int64_t origin[2];
    box_render_ripples_window(cx - f->frame[0], cz - f->frame[1], cell, resolution, origin);

    box_render_water_ripples_t *rec = ecs_vec_append_t(
        NULL, &p->water_ripples, box_render_water_ripples_t);
    ecs_os_memset_t(rec, 0, box_render_water_ripples_t);
    box_render_packet_use(p, BOX_RENDER_SHADER_WATER_RIPPLES);
    rec->water = water;
    rec->scene = scene;
    rec->resolution = (uint32_t)resolution;
    rec->steps = steps;
    rec->reset = reset;
    for (k = 0; k < 2; k ++) {
        int64_t shift = reset ? resolution : origin[k] - f->origin[k];
        shift = shift < -resolution ? -resolution : shift;
        rec->shift[k] = (int32_t)(shift > resolution ? resolution : shift);
        rec->origin[k] = (int32_t)(((origin[k] % resolution) + resolution) % resolution);
        f->origin[k] = origin[k];
    }

    rec->cell = cell;
    box_render_ripples_wave(ripples, cell, &rec->courant2, &rec->keep);
    rec->corner[0] = (float)((double)origin[0] * cell + f->frame[0] - l->origin[0]);
    rec->corner[1] = (float)((double)origin[1] * cell + f->frame[1] - l->origin[2]);
    rec->height = (float)((t ? t->position[1] : 0.0) - l->origin[1]);
    rec->strength = isfinite(ripples->strength) ? ripples->strength : 0.0f;
    box_render_ripples_foam(ripples, cell, &rec->foam_spread, &rec->foam_keep, &rec->crest);
    rec->source_first = ecs_vec_count(&p->ripple_sources);
    if (flow && isfinite(flow->velocity[0]) && isfinite(flow->velocity[1])) {
        rec->velocity[0] = flow->velocity[0];
        rec->velocity[1] = flow->velocity[1];
    }

    vec3 at = { 0, 0, 0 };
    for (k = 0; k < 3 && t; k ++) {
        at[k] = (float)t->position[k];
    }

    int32_t sector = box_render_place_sector(world, scene, water, at);
    box_ripples_push_flows(world, p, l, rec, sector, f);
    if (steps) {
        box_ripples_push_sources(world, p, l, rec, sector, from_frame, f);
        box_ripples_push_impulses(p, l, queue, taken, rec, f);
    }
}

/** Step the fields of WaterRipples of the world and append them to the packet.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractRipples(
    ecs_iter_t *it)
{
    box_render_ripples_state_t *l = it->ctx;
    ecs_world_t *world = it->world;
    box_render_packet_t *p = box_render_packet(world);
    ecs_vec_t *queue = box_material_ripples_queue(world);
    int32_t queued = queue ? ecs_vec_count(queue) : 0, i;
    bool *taken = queued ? ecs_os_calloc_n(bool, queued) : NULL;
    bool *known = queued ? ecs_os_calloc_n(bool, queued) : NULL;
    double delta = isfinite(p->effect_delta) && p->effect_delta > 0.0f ?
        (double)p->effect_delta : 0.0;
    l->frame ++;
    box_dvec3_copy(p->origin, l->origin);
    ecs_vec_clear(&l->scenes);
    box_ripples_sources(world, it->stage, l, delta);

    ecs_iter_t fit = ecs_query_iter(world, l->fields);
    while (ecs_query_next(&fit)) {
        const WaterRipples *ripples = ecs_field(&fit, WaterRipples, 0);
        const WorldTransform *transforms = ecs_field(&fit, WorldTransform, 2);
        RenderRippleField *fields = ecs_field(&fit, RenderRippleField, 4);
        bool spread = box_transform_spread(world, fit.table);
        for (i = 0; i < fit.count; i ++) {
            const WaterRipples *r = &ripples[i];
            ecs_entity_t scene = box_view_scene_field(&fit, 3, i);
            if (!isfinite(r->size) || r->size <= 0.0f ||
                !(box_render_scene_features(world, scene) & BOX_RENDER_FEATURE_WATER))
            {
                continue;
            }

            if (box_ripples_scene_taken(l, scene)) {
                if (!l->warned) {
                    char *name = ecs_get_path(world, fit.entities[i]);
                    ecs_err("WaterRipples of '%s': its scene already has a field, only the "
                        "first one simulates", name);
                    ecs_os_free(name);
                    l->warned = true;
                }

                continue;
            }

            WorldTransform buf;
            const WorldTransform *t = spread
                ? box_transform_spread_world(world, fit.entities[i], &buf)
                : transforms ? &transforms[i] : NULL;
            RenderRippleField scratch = {0};
            if (!fields) {
                ecs_add(it->stage, fit.entities[i], RenderRippleField);
            }

            int32_t first = ecs_vec_count(&p->water_ripples);
            box_ripples_field(world, p, l, fields ? &fields[i] : &scratch, fit.entities[i], r, t,
                scene, queue, taken);
            const box_render_water_ripples_t *rec = ecs_vec_get_t(
                &p->water_ripples, box_render_water_ripples_t, first);
            int32_t j;
            for (j = 0; j < queued; j ++) {
                const box_material_ripple_t *q = ecs_vec_get_t(queue, box_material_ripple_t, j);
                if (q->water == rec->water) {
                    known[j] = true;
                }
            }
        }
    }

    if (queued) {
        ecs_vec_clear(&l->keep);
        for (i = 0; i < queued; i ++) {
            if (known[i] && !taken[i]) {
                *ecs_vec_append_t(NULL, &l->keep, box_material_ripple_t) =
                    *ecs_vec_get_t(queue, box_material_ripple_t, i);
            }
        }

        int32_t kept = ecs_vec_count(&l->keep);
        ecs_vec_set_count_t(NULL, queue, box_material_ripple_t, kept);
        if (kept) {
            ecs_os_memcpy_n(ecs_vec_first(queue), ecs_vec_first(&l->keep),
                box_material_ripple_t, kept);
        }
    }

    ecs_os_free(taken);
    ecs_os_free(known);
}

/** Give the copy of a field record no state, so the copy starts its own field.
 *
 * @param dst_ptr The destination values
 * @param src_ptr The source values
 * @param count Number of values
 * @param ti Type info
 */
static void box_ripples_field_copy(
    void *dst_ptr,
    const void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)src_ptr;
    (void)ti;
    ecs_os_memset(dst_ptr, 0, count * ECS_SIZEOF(RenderRippleField));
}

/** Give the copy of a mover record no motion, so the copy starts still.
 *
 * @param dst_ptr The destination values
 * @param src_ptr The source values
 * @param count Number of values
 * @param ti Type info
 */
static void box_ripples_mover_copy(
    void *dst_ptr,
    const void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)src_ptr;
    (void)ti;
    ecs_os_memset(dst_ptr, 0, count * ECS_SIZEOF(RenderRippleMover));
}

/** Free the state of the ripple extract.
 *
 * @param ctx The state
 */
static void box_ripples_free(
    void *ctx)
{
    box_render_ripples_state_t *l = ctx;
    ecs_vec_fini_t(NULL, &l->entries, box_ripple_entry_t);
    ecs_vec_fini_t(NULL, &l->scenes, ecs_entity_t);
    ecs_vec_fini_t(NULL, &l->keep, box_material_ripple_t);
    ecs_vec_fini_t(NULL, &l->candidates, box_ripple_candidate_t);
    ecs_os_free(l);
}

void box_render_water_ripples_init(
    ecs_world_t *world)
{
    box_render_ripples_state_t *l = ecs_os_calloc_t(box_render_ripples_state_t);
    ecs_vec_init_t(NULL, &l->entries, box_ripple_entry_t, 0);
    ecs_vec_init_t(NULL, &l->scenes, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &l->keep, box_material_ripple_t, 0);
    ecs_vec_init_t(NULL, &l->candidates, box_ripple_candidate_t, 0);
    ECS_COMPONENT_DEFINE(world, RenderRippleField);
    ecs_set_hooks(world, RenderRippleField, {
        .ctor = flecs_default_ctor,
        .copy = box_ripples_field_copy
    });
    ecs_add_pair(world, ecs_id(RenderRippleField), EcsOnInstantiate, EcsDontInherit);
    box_types_status(world, ecs_id(WaterRipples), ecs_id(RenderRippleField));
    ECS_COMPONENT_DEFINE(world, RenderRippleMover);
    ecs_set_hooks(world, RenderRippleMover, {
        .ctor = flecs_default_ctor,
        .copy = box_ripples_mover_copy
    });
    ecs_add_pair(world, ecs_id(RenderRippleMover), EcsOnInstantiate, EcsDontInherit);
    box_types_status(world, ecs_id(RippleSource), ecs_id(RenderRippleMover));
    l->fields = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "WaterRippleFields" }),
        .terms = {
            { .id = ecs_id(WaterRipples), .inout = EcsIn },
            { .id = ecs_id(Water), .inout = EcsInOutNone },
            { .id = ecs_id(WorldTransform), .inout = EcsIn, .oper = EcsOptional },
            {
                .id = ecs_id(Scene),
                .src.id = EcsSelf | EcsUp,
                .trav = EcsChildOf,
                .inout = EcsInOutNone,
                .oper = EcsOptional
            },
            { .id = ecs_id(RenderRippleField), .inout = EcsInOut, .oper = EcsOptional }
        },
        .cache_kind = EcsQueryCacheAuto
    });
    l->sources = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "RippleSources" }),
        .terms = {
            { .id = ecs_id(RippleSource), .inout = EcsIn },
            { .id = ecs_id(WorldTransform), .inout = EcsIn },
            {
                .id = ecs_id(Scene),
                .src.id = EcsSelf | EcsUp,
                .trav = EcsChildOf,
                .inout = EcsInOutNone,
                .oper = EcsOptional
            },
            { .id = ecs_id(RenderRippleMover), .inout = EcsInOut, .oper = EcsOptional }
        },
        .cache_kind = EcsQueryCacheAuto
    });

    l->flows = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "WaterRippleFlows" }),
        .terms = {
            { .id = ecs_id(Water), .inout = EcsInOutNone },
            { .id = ecs_id(WaterFlow), .inout = EcsIn },
            { .id = ecs_id(ShapeMesh), .inout = EcsIn },
            { .id = ecs_id(WorldTransform), .inout = EcsIn, .oper = EcsOptional },
            {
                .id = ecs_id(Scene),
                .src.id = EcsSelf | EcsUp,
                .trav = EcsChildOf,
                .inout = EcsInOutNone,
                .oper = EcsOptional
            },
            { .id = ecs_id(ShapeSurface), .inout = EcsIn, .oper = EcsOptional }
        },
        .cache_kind = EcsQueryCacheAuto
    });

    ECS_COMPONENT_DEFINE(world, RenderRipples);
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.WaterRipples" }),
        .phase = RenderExtract,
        .run = BoxRenderExtractRipples,
        .ctx = l
    });
    box_state_hooks(world, RenderRipples, box_ripples_free);
    ecs_singleton_set(world, RenderRipples, { l });
}
