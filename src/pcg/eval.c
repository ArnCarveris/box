/**
 * @file pcg/eval.c
 * @brief The evaluator of the placement grammar: lattices of candidates fixed in the world,
 * ids and random values of elements, the ground they read, the conditions of pcg.When and the
 * productions that derive points and instances from a region, in the layout or dressing stage.
 */

#include "pcg.h"
#include "../terrain/terrain.h"
#include <math.h>

/** Intensity of the Poisson disk process of a spacing d, times d squared: (1 - e^-2pi) / pi */
#define BOX_PCG_POISSON_RATE (0.31769)

/** Mixed into the id of an instance a production places */
#define BOX_PCG_PLACE_KEY (0x91ACE5ull)

uint64_t box_pcg_hash(
    uint64_t a,
    uint64_t b,
    uint64_t c)
{
    uint64_t h = box_random_mix(a + BOX_RANDOM_GOLDEN);
    h = box_random_mix(h ^ (b * 0xC2B2AE3D27D4EB4Full));
    h = box_random_mix(h ^ (c * 0x165667B19E3779F9ull));

    return h;
}

uint64_t box_pcg_cell_hash(
    int32_t seed,
    int64_t ix,
    int64_t iz,
    uint32_t salt)
{
    uint64_t h = box_random_mix((uint64_t)(uint32_t)seed ^ ((uint64_t)salt << 32));
    h = box_random_mix(h ^ ((uint64_t)ix * BOX_RANDOM_GOLDEN));
    h = box_random_mix(h ^ ((uint64_t)iz * 0xC2B2AE3D27D4EB4Full));

    return h;
}

double box_pcg_random(
    const box_pcg_elem_t *elem,
    uint32_t salt)
{
    uint64_t h = elem->cell ? box_pcg_cell_hash(elem->seed, elem->ix, elem->iz, salt) :
        box_pcg_hash(elem->id, salt, 0x5A17ull);

    return box_random_double(h);
}

bool box_pcg_lattice_init(
    box_pcg_lattice_t *lat,
    float density,
    float spacing,
    ScatterMode mode,
    int32_t seed)
{
    double d = (double)density / 100.0;
    double s = spacing > 0 ? (double)spacing : 0.0;
    bool result = d > 0 && isfinite(d) && isfinite(s);
    *lat = (box_pcg_lattice_t){ .seed = seed, .mode = mode };
    if (result && mode == ScatterPoisson) {
        double r = s > 0 ? s : sqrt(BOX_PCG_POISSON_RATE / d);
        double rate = BOX_PCG_POISSON_RATE / (r * r);
        lat->spacing = r;
        lat->lattice = r / sqrt(2.0);
        lat->jitter = lat->lattice;
        lat->keep = d < rate ? d / rate : 1.0;
    } else if (result && mode == ScatterRandom) {
        lat->lattice = sqrt(1.0 / (16 * d));
        lat->jitter = lat->lattice;
        lat->keep = 1.0 / 16;
    } else if (result) {
        double lattice = sqrt(1.0 / d);
        lat->lattice = lattice > s ? lattice : s;
        lat->spacing = s;
        lat->jitter = lat->lattice - s;
        lat->keep = d * lat->lattice * lat->lattice;
        lat->keep = lat->keep < 1.0 ? lat->keep : 1.0;
    }

    return result && lat->lattice > 0;
}

/** Get a random value of a lattice cell in [0, 1).
 *
 * @param lat The lattice
 * @param ix Column of the cell
 * @param iz Row of the cell
 * @param salt What the value is for
 * @return The value
 */
static double box_pcg_lattice_random(
    const box_pcg_lattice_t *lat,
    int64_t ix,
    int64_t iz,
    uint32_t salt)
{
    return box_random_double(box_pcg_cell_hash(lat->seed, ix, iz, salt));
}

void box_pcg_lattice_candidate(
    const box_pcg_lattice_t *lat,
    int64_t ix,
    int64_t iz,
    double out[2])
{
    double margin = (lat->lattice - lat->jitter) * 0.5;
    out[0] = (double)ix * lat->lattice + margin +
        box_pcg_lattice_random(lat, ix, iz, BOX_PCG_SALT_X) * lat->jitter;
    out[1] = (double)iz * lat->lattice + margin +
        box_pcg_lattice_random(lat, ix, iz, BOX_PCG_SALT_Z) * lat->jitter;
}

bool box_pcg_lattice_spaced(
    const box_pcg_lattice_t *lat,
    int64_t ix,
    int64_t iz,
    const double p[2])
{
    bool result = true;
    int32_t dx, dz;
    if (lat->mode == ScatterPoisson) {
        uint64_t own = box_pcg_cell_hash(lat->seed, ix, iz, BOX_PCG_SALT_PRIORITY);
        double d2 = lat->spacing * lat->spacing;
        for (dz = -2; dz <= 2 && result; dz ++) {
            for (dx = -2; dx <= 2 && result; dx ++) {
                uint64_t other = box_pcg_cell_hash(lat->seed, ix + dx, iz + dz,
                    BOX_PCG_SALT_PRIORITY);
                bool higher = other > own || (other == own && (dz > 0 || (!dz && dx > 0)));
                double q[2];
                if ((!dx && !dz) || !higher) {
                    continue;
                }

                box_pcg_lattice_candidate(lat, ix + dx, iz + dz, q);
                result = (q[0] - p[0]) * (q[0] - p[0]) + (q[1] - p[1]) * (q[1] - p[1]) >= d2;
            }
        }
    }

    if (result && lat->keep < 1.0) {
        result = box_pcg_lattice_random(lat, ix, iz, BOX_PCG_SALT_KEEP) < lat->keep;
    }

    return result;
}

void box_pcg_lattice_elem(
    const box_pcg_lattice_t *lat,
    int64_t ix,
    int64_t iz,
    const double p[2],
    box_pcg_elem_t *out)
{
    uint64_t bits;
    ecs_os_memcpy(&bits, &lat->lattice, ECS_SIZEOF(bits));
    *out = (box_pcg_elem_t){
        .id = box_pcg_hash(box_pcg_cell_hash(lat->seed, ix, iz, BOX_PCG_SALT_ID), bits, 0),
        .x = p[0], .z = p[1], .cell = true, .seed = lat->seed, .ix = ix, .iz = iz
    };
}

ecs_entity_t box_pcg_terrain(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t result = 0;
    if (e && ecs_id(Terrain) && ecs_is_alive(world, e) && ecs_has(world, e, Terrain)) {
        result = e;
    }

    return result;
}

void box_pcg_ground_init(
    double plane,
    box_pcg_ground_t *out)
{
    *out = (box_pcg_ground_t){ .plane = plane };
}

void box_pcg_sample(
    const box_pcg_ground_t *g,
    double x,
    double z,
    box_pcg_sample_t *out)
{
    *out = (box_pcg_sample_t){ .x = x, .z = z, .y = g->plane, .normal = {0, 1, 0} };
    double h;
    if (g->sampler && box_terrain_sampler_ground(g->sampler, x, z, &h, out->normal)) {
        out->y = h;
        out->height = (float)(h - g->plane);
        out->slope = glm_deg(acosf(glm_clamp(out->normal[1], -1, 1)));
    }
}

float box_pcg_range_weight(
    const PcgRange *r,
    float v)
{
    float result = 1.0f;
    if (r->min != 0 || r->max != 0 || r->fade != 0) {
        float hi = r->max < r->min ? INFINITY : r->max;
        float d = v < r->min ? r->min - v : v > hi ? v - hi : 0;
        result = d <= 0 ? 1.0f : r->fade > 0 ? 1.0f - d / r->fade : 0.0f;
        result = result > 0 ? result : 0;
    }

    return result;
}

void box_pcg_eval_init(
    box_pcg_eval_t *ev,
    ecs_world_t *world,
    const box_pcg_program_t *program,
    const box_pcg_ground_t *ground,
    const double own[4],
    ecs_vec_t *out)
{
    int32_t i;
    *ev = (box_pcg_eval_t){ .world = world, .program = program, .ground = *ground,
        .out = out, .limit = BOX_PCG_ALL, .group = -1, .stage = BOX_PCG_DRESSING, .gate = -1 };
    for (i = 0; i < 4; i ++) {
        ev->own[i] = own[i];
        ev->rect[i] = own[i] + (i < 2 ? -program->margin : program->margin);
    }
}

void box_pcg_gate_add(
    box_pcg_eval_t *ev,
    uint64_t id,
    double x,
    double z,
    const box_pcg_when_t *when,
    float factor,
    float random)
{
    box_pcg_gate_t *list = ecs_vec_first_t(ev->gates, box_pcg_gate_t);
    int32_t i, n = ecs_vec_count(ev->gates);
    for (i = 0; i < n && list[i].id != id; i ++) { }
    if (i == n) {
        box_pcg_gate_t *g = ecs_vec_append_t(NULL, ev->gates, box_pcg_gate_t);
        *g = (box_pcg_gate_t){ .id = id, .x = x, .z = z, .factor = factor, .random = random };
        if (when) {
            g->height = when->height;
            g->slope = when->slope;
        }
    }

    ev->gate = i;
}

/** Check whether the slope and height of the condition of a production become a gate the GPU
 * evaluates on the authored ground: those of the layout, and all of an evaluation of the layout.
 *
 * @param ev The evaluation
 * @param prod The production
 * @return Whether they do
 */
static bool box_pcg_gated(
    const box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod)
{
    const box_pcg_when_t *w = &prod->when;

    return prod->has_when && (prod->layout || ev->stage != BOX_PCG_DRESSING) &&
        (w->slope.min || w->slope.max || w->slope.fade || w->height.min || w->height.max ||
        w->height.fade);
}

/** Get the weight of the condition of a production on a point: the product of its ranges, its
 * materials, its chance, its relations and the weight of the material it is bound to.
 *
 * @param ev The evaluation
 * @param prod The production
 * @param elem The point
 * @param g The ground under the point
 * @param gated Whether its slope and height are left to a gate
 * @return The weight, 0 for a material or a field, which the plane does not have, negative
 * while a relation waits
 */
static float box_pcg_when_weight(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem,
    box_pcg_sample_t *g,
    bool gated)
{
    const box_pcg_when_t *w = &prod->when;
    float result = prod->material ? 0.0f : 1.0f;
    if (result > 0 && prod->has_when) {
        result *= (gated ? 1.0f : box_pcg_range_weight(&w->height, g->height)) * w->chance;
    }

    if (result > 0 && prod->has_when && !gated &&
        (w->slope.min || w->slope.max || w->slope.fade))
    {
        result *= box_pcg_range_weight(&w->slope, g->slope);
    }

    if (prod->has_when && ((w->field >= 0 && w->field < 4) || w->material_count)) {
        result = 0.0f;
    }

    if (result > 0 && prod->has_when && (w->edge.min || w->edge.max || w->edge.fade)) {
        double inside = -box_pcg_region_distance(ev, elem->in, g->x, g->z);
        result *= box_pcg_range_weight(&w->edge, (float)inside);
    }

    if (result > 0 && (prod->has_when || ev->shape_entity) &&
        !box_pcg_when_model(ev, w, g->x, g->z)) {
        result = 0;
    }

    if (result > 0 && prod->has_when && w->relation_count && ev->pw) {
        float r = box_pcg_relations_weight(ev, prod, elem);
        result = r < 0 ? -1.0f : result * r;
    }

    return result;
}

/** Decide whether the condition of a production keeps a point. A point a production with a
 * relation to its own group keeps is the origin of what derives from it.
 *
 * @param ev The evaluation
 * @param prod The production
 * @param elem The point, its origin set when it becomes one
 * @param g The ground under it
 * @return BOX_PCG_KEPT or BOX_PCG_FILTERED
 */
static int32_t box_pcg_when_keep(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    box_pcg_elem_t *elem,
    box_pcg_sample_t *g)
{
    int32_t result = BOX_PCG_KEPT;
    if (prod->has_when || prod->material || ev->area) {
        bool gated = box_pcg_gated(ev, prod);
        float w = g ? box_pcg_when_weight(ev, prod, elem, g, gated) : -1.0f;
        uint32_t salt = BOX_PCG_SALT_WHEN + 16u * (uint32_t)prod->index;
        float r = (float)box_pcg_random(elem, salt);
        bool keep = w >= 1.0f || (w > 0 && r < w);
        result = keep ? BOX_PCG_KEPT : BOX_PCG_FILTERED;
        if (keep && gated && ev->gates) {
            box_pcg_gate_add(ev, box_pcg_hash(elem->id, (uint64_t)prod->index,
                BOX_PCG_GATE_KEY), g->x, g->z, &prod->when, w, r);
        }
    }

    if (result == BOX_PCG_KEPT && prod->group_relation && !elem->origin) {
        elem->origin = elem->id;
        elem->rank = prod->rank;
    }

    return result;
}

/** Check whether a point is inside a region.
 *
 * @param ev The evaluation
 * @param in The region, NULL for that of the evaluation
 * @param x Absolute X
 * @param z Absolute Z
 * @return Whether it is
 */
static bool box_pcg_inside(
    const box_pcg_eval_t *ev,
    const box_pcg_region_t *in,
    double x,
    double z)
{
    return box_pcg_region_distance(ev, in, x, z) < 0;
}

/** Check whether a point is in the chunk of an evaluation, which keeps what lands in it.
 *
 * @param ev The evaluation
 * @param x Absolute X
 * @param z Absolute Z
 * @return Whether it is
 */
static bool box_pcg_owned(
    const box_pcg_eval_t *ev,
    double x,
    double z)
{
    return x >= ev->own[0] && z >= ev->own[1] && x < ev->own[2] && z < ev->own[3];
}

/** Pick the item of a point by the weights of the items.
 *
 * @param place The prefabs
 * @param elem The point
 * @param salt Salt of the pick
 * @return Index of the item, -1 for none
 */
static int32_t box_pcg_pick_item(
    const box_pcg_place_t *place,
    const box_pcg_elem_t *elem,
    uint32_t salt)
{
    float r = (float)box_pcg_random(elem, salt) * place->weight;
    int32_t result = -1, i;
    for (i = 0; i < BOX_PCG_ITEMS; i ++) {
        if (!place->items[i].prefab || place->items[i].weight <= 0) {
            continue;
        }

        result = i;
        r -= place->items[i].weight;
        if (r < 0) {
            break;
        }
    }

    return result;
}

/** Append a placement when its point is in the chunk and the evaluation has room.
 *
 * @param ev The evaluation
 * @param prod The production that places it
 * @param id Id of the instance
 * @param prefab The prefab
 * @param item Index of the item of the production
 * @param kinds Kinds of the instance
 * @param tags Kind tags added to it, NULL for none
 * @param elem The point it derives from, its origin and rank passed on
 * @param p Its absolute position
 * @param r Its rotation
 * @param s Its scale
 */
static void box_pcg_append(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    uint64_t id,
    ecs_entity_t prefab,
    int32_t item,
    uint64_t kinds,
    const ecs_entity_t *tags,
    const box_pcg_elem_t *elem,
    const Position *p,
    const Rotation *r,
    const Scale *s)
{
    if (ev->cap > 0 && ecs_vec_count(ev->out) >= ev->cap) {
        goto done;
    }

    box_pcg_placement_t *out = ecs_vec_append_t(NULL, ev->out, box_pcg_placement_t);
    *out = (box_pcg_placement_t){
        .production = prod->entity,
        .id = id, .prefab = prefab, .item = item, .p = *p, .r = *r, .s = *s, .kinds = kinds,
        .tags = tags, .origin = elem->origin, .rank = elem->rank, .stratum = prod->stratum,
        .group = prod->group, .gate = ev->gate
    };
    if (prod->placement.edge_distance > 0) {
        float inside = (float)-box_pcg_region_distance(ev, elem->in, p->x, p->z);
        float t = glm_clamp(inside / prod->placement.edge_distance, 0, 1);
        float scale = glm_lerp(prod->placement.edge_scale, 1, t * t * (3 - 2 * t));
        out->s.x *= scale;
        out->s.y *= scale;
        out->s.z *= scale;
    }

done:
    return;
}

/** Place an instance at a point or on a rectangle: on the ground, with a random yaw, the tilt
 * toward the normal of the ground by align and a random scale, when the point is in the chunk.
 * A fit centers it on a rectangle facing its front, and FitStretch scales it to the rectangle.
 *
 * The rotation is yaw, then pitch, then roll (Ry * Rx * Rz), so its up (-sin roll,
 * cos roll cos pitch, cos roll sin pitch) before the yaw is the tilted up turned back by it.
 *
 * @param ev The evaluation
 * @param prod The production that places it
 * @param place The prefabs
 * @param fit How it fits a rectangle
 * @param elem The point or rectangle
 * @param g The ground under a point, NULL for a region
 */
static void box_pcg_place_point(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_place_t *place,
    PcgFit fit,
    const box_pcg_elem_t *elem,
    box_pcg_sample_t *g)
{
    uint32_t salt = 16u * (uint32_t)prod->index;
    int32_t item = -1;
    box_pcg_sample_t own;
    box_pcg_region_t rect;
    bool fitted = false;
    double x = elem->x, z = elem->z;
    if (elem->region) {
        if (!box_pcg_region_as_rect(ev, elem->in, &rect)) {
            goto done;
        }

        x = rect.c[0];
        z = rect.c[1];
        fitted = fit != FitNone;
        box_pcg_sample(&ev->ground, x, z, &own);
        g = &own;
    }

    if (!g || !box_pcg_owned(ev, x, z) ||
        (item = box_pcg_pick_item(place, elem, BOX_PCG_SALT_ITEM + salt)) < 0)
    {
        goto done;
    }

    float align = place->align < 0 ? 0 : place->align > 1 ? 1 : place->align;
    float yaw = fitted ? (float)atan2(-rect.v[0], -rect.v[1]) :
        (float)(box_pcg_random(elem, BOX_PCG_SALT_YAW + salt) * (double)place->yaw *
        GLM_PI / 180.0);
    yaw += glm_rad(prod->placement.yaw.min);
    float t = (float)box_pcg_random(elem, BOX_PCG_SALT_SCALE + salt);
    float scale = place->scale_min + (place->scale_max - place->scale_min) * t;
    vec3 up = {0, 1, 0}, n;
    glm_vec3_lerp(up, g->normal, align, n);
    if (glm_vec3_norm(n) > 1e-6f) {
        glm_vec3_normalize(n);
    } else {
        glm_vec3_copy(up, n);
    }

    float cy = cosf(yaw), sy = sinf(yaw);
    float nx = n[0] * cy - n[2] * sy, nz = n[0] * sy + n[2] * cy;
    nx = nx < -1 ? -1 : nx > 1 ? 1 : nx;
    bool stretch = fitted && fit == FitStretch;
    Position p = { x, g->y, z };
    if (prod->placement.water) {
        box_pcg_eval_water(ev, (vec3){ x, g->y, z }, &p.y);
    }

    p.y -= place->sink;

    Rotation r = { atan2f(nz, n[1]), yaw, asinf(-nx) };
    Scale s = { stretch ? (float)(2.0 * rect.h[0]) : scale, scale,
        stretch ? (float)(2.0 * rect.h[1]) : scale };
    int32_t before = ecs_vec_count(ev->out);
    box_pcg_append(ev, prod, box_pcg_hash(elem->id, (uint64_t)prod->index, BOX_PCG_PLACE_KEY),
        place->items[item].prefab, item, place->item_kinds[item],
        place->kinds[0] ? place->kinds : NULL, elem, &p, &r, &s);
    if (ecs_vec_count(ev->out) > before) {
        box_pcg_placement_t *output = ecs_vec_last_t(ev->out, box_pcg_placement_t);
        output->align = align;
        if (elem->region) {
            output->width = (float)(rect.h[0] * 2);
            output->depth = (float)(rect.h[1] * 2);
        }
    }

done:
    return;
}

static void box_pcg_run_rule(
    box_pcg_eval_t *ev,
    int32_t rule,
    const box_pcg_elem_t *elem,
    box_pcg_sample_t *g);

/** Hand an element to what a production emits: run a rule on it or place a prefab, centered on
 * a rectangle facing its front.
 *
 * @param ev The evaluation
 * @param prod The production
 * @param emit What it emits
 * @param elem The element
 * @param g The ground under a point, NULL for a region
 */
static void box_pcg_emit(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_emit_t *emit,
    const box_pcg_elem_t *elem,
    box_pcg_sample_t *g)
{
    if (emit->rule >= 0) {
        box_pcg_run_rule(ev, emit->rule, elem, g);
    } else if (emit->prefab && (g || elem->region) && ev->stage != BOX_PCG_LAYOUT) {
        box_pcg_place_t place;
        const PcgPlacement *p = &prod->placement;
        float yaw = p->yaw.min || p->yaw.max ? p->yaw.max - p->yaw.min : 360;
        float scale = p->scale.min > 0 ? p->scale.min : 1;
        box_pcg_place_init(&place, &(box_pcg_weight_t){ emit->prefab, 1 }, 1,
            p->align, yaw, scale, p->scale.max > 0 ? p->scale.max : scale, p->sink);
        place.item_kinds[0] = emit->kinds;
        box_pcg_place_point(ev, prod, &place, FitCenter, elem, g);
    } else if (g && prod->place.weight > 0 && ev->stage != BOX_PCG_LAYOUT) {
        box_pcg_place_point(ev, prod, &prod->place, FitNone, elem, g);
    }
}



void box_pcg_hand(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_emit_t *emit,
    const box_pcg_elem_t *elem)
{
    double b[4], m = ev->program->margin;
    box_pcg_region_t rect;
    box_pcg_region_bounds(ev, elem->in, b);
    if (b[0] - m > ev->rect[2] || b[2] + m < ev->rect[0] || b[1] - m > ev->rect[3] ||
        b[3] + m < ev->rect[1])
    {
        goto done;
    }

    int32_t gate = ev->gate;
    if ((prod->has_when || prod->material) && box_pcg_region_as_rect(ev, elem->in, &rect)) {
        box_pcg_elem_t at = *elem;
        box_pcg_sample_t g;
        at.x = rect.c[0];
        at.z = rect.c[1];
        if (!box_pcg_keep_at(ev, prod, &at, &g)) {
            goto done;
        }
    }

    box_pcg_emit(ev, prod, emit, elem, NULL);
done:
    ev->gate = gate;
}

bool box_pcg_keep_at(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    box_pcg_elem_t *elem,
    box_pcg_sample_t *g)
{
    box_pcg_sample(&ev->ground, elem->x, elem->z, g);

    return box_pcg_when_keep(ev, prod, elem, g) == BOX_PCG_KEPT;
}

bool box_pcg_when_deferred(
    const box_pcg_prod_t *prod)
{
    const box_pcg_when_t *w = &prod->when;

    return prod->op == BoxPcgAlong && !prod->group_relation && (prod->material ||
        (prod->has_when && (w->relation_count || w->material_count ||
        (w->field >= 0 && w->field < 4))));
}

void box_pcg_put(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    box_pcg_elem_t *elem,
    ecs_entity_t prefab,
    int32_t item,
    uint64_t kinds,
    float yaw,
    float stretch)
{
    box_pcg_sample_t g;
    int32_t gate = ev->gate;
    bool deferred = ev->stage == BOX_PCG_REGIONS && box_pcg_when_deferred(prod);
    box_pcg_sample(&ev->ground, elem->x, elem->z, &g);
    if (!prefab || !box_pcg_owned(ev, elem->x, elem->z) ||
        ((prod->has_when || ev->area) && !deferred &&
        box_pcg_when_keep(ev, prod, elem, &g) != BOX_PCG_KEPT))
    {
        goto done;
    }

    const PcgPlacement *placement = &prod->placement;
    float turn = (float)box_pcg_random(elem, BOX_PCG_SALT_YAW);
    float size = (float)box_pcg_random(elem, BOX_PCG_SALT_SCALE);
    yaw += glm_rad(glm_lerp(placement->yaw.min, placement->yaw.max, turn));
    float scale = placement->scale.max ?
        glm_lerp(placement->scale.min, placement->scale.max, size) : 1;
    Position p = { elem->x, g.y, elem->z };
    if (placement->water) {
        box_pcg_eval_water(ev, (vec3){ elem->x, g.y, elem->z }, &p.y);
    }

    p.y -= placement->sink;

    vec3 up = { 0, 1, 0 }, normal;
    glm_vec3_lerp(up, g.normal, glm_clamp(placement->align, 0, 1), normal);
    glm_vec3_normalize(normal);
    float nx = normal[0] * cosf(yaw) - normal[2] * sinf(yaw);
    float nz = normal[0] * sinf(yaw) + normal[2] * cosf(yaw);
    Rotation r = { atan2f(nz, normal[1]), yaw, asinf(glm_clamp(-nx, -1, 1)) };
    Scale s = { stretch * scale, scale, scale };
    int32_t before = ecs_vec_count(ev->out);
    box_pcg_append(ev, prod, box_pcg_hash(elem->id, (uint64_t)prod->index, BOX_PCG_PLACE_KEY),
        prefab, item, kinds, NULL, elem, &p, &r, &s);
    if (deferred && ecs_vec_count(ev->out) > before) {
        box_pcg_placement_t *pl = ecs_vec_last_t(ev->out, box_pcg_placement_t);
        pl->cond = (int32_t)(prod - ecs_vec_first_t(&ev->program->prods, box_pcg_prod_t)) + 1;
        pl->random = (float)box_pcg_random(elem,
            BOX_PCG_SALT_WHEN + 16u * (uint32_t)prod->index);
    }
done:
    ev->gate = gate;
}

int32_t box_pcg_scatter_accept(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_lattice_t *lat,
    int64_t ix,
    int64_t iz,
    const double p[2],
    box_pcg_elem_t *elem,
    box_pcg_sample_t *g)
{
    int32_t result = BOX_PCG_KEPT;
    box_pcg_lattice_elem(lat, ix, iz, p, elem);
    if (!box_pcg_lattice_spaced(lat, ix, iz, p)) {
        result = BOX_PCG_THINNED;
    } else {
        box_pcg_sample(&ev->ground, p[0], p[1], g);
        result = box_pcg_when_keep(ev, prod, elem, g);
    }

    if (result == BOX_PCG_KEPT && prod->filter) {
        result = prod->filter(ev, prod->filter_ctx, elem, g);
    }

    return result;
}

/** Count the outcome of a candidate.
 *
 * @param stats The counts
 * @param outcome The outcome
 */
static void box_pcg_count(
    box_pcg_stats_t *stats,
    int32_t outcome)
{
    stats->candidates ++;
    stats->thinned += outcome == BOX_PCG_THINNED;
    stats->filtered += outcome == BOX_PCG_FILTERED;
    stats->avoided += outcome == BOX_PCG_AVOIDED;
}

/** Scatter points over a region within the rectangle of the evaluation and hand them on.
 *
 * @param ev The evaluation
 * @param prod The scatter
 * @param elem The region
 */
static void box_pcg_scatter(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem)
{
    box_pcg_lattice_t lat;
    double r[4] = { ev->rect[0], ev->rect[1], ev->rect[2], ev->rect[3] }, b[4];
    int32_t seed = prod->fixed_seed ? prod->seed :
        (int32_t)(uint32_t)box_pcg_hash(elem->id, (uint64_t)prod->index, 0) ^ prod->seed;
    int64_t ix, iz;
    if (!elem->region ||
        !box_pcg_lattice_init(&lat, prod->density, prod->spacing, prod->mode, seed))
    {
        goto done;
    }

    box_pcg_region_bounds(ev, elem->in, b);
    if (prod->when.within && ecs_is_alive(ev->world, prod->when.within)) {
        box_pcg_shape_t mask;
        if (box_pcg_shape_init(ev->world, prod->when.within, 0, &mask)) {
            b[0] = fmax(b[0], mask.bounds[0]);
            b[1] = fmax(b[1], mask.bounds[1]);
            b[2] = fmin(b[2], mask.bounds[2]);
            b[3] = fmin(b[3], mask.bounds[3]);
        }

        box_pcg_shape_fini(&mask);
    }

    r[0] = r[0] > b[0] ? r[0] : b[0];
    r[1] = r[1] > b[1] ? r[1] : b[1];
    r[2] = r[2] < b[2] ? r[2] : b[2];
    r[3] = r[3] < b[3] ? r[3] : b[3];
    if (r[2] <= r[0] || r[3] <= r[1]) {
        goto done;
    }

    int64_t x0 = (int64_t)floor(r[0] / lat.lattice), x1 = (int64_t)floor(r[2] / lat.lattice);
    int64_t z0 = (int64_t)floor(r[1] / lat.lattice), z1 = (int64_t)floor(r[3] / lat.lattice);
    if ((double)(x1 - x0 + 1) * (double)(z1 - z0 + 1) > BOX_PCG_MAX_CANDIDATES) {
        ecs_warn("Scatter: more than %d candidates, density too high for the region",
            BOX_PCG_MAX_CANDIDATES);
        goto done;
    }

    for (iz = z0; iz <= z1; iz ++) {
        for (ix = x0; ix <= x1; ix ++) {
            box_pcg_elem_t point;
            box_pcg_sample_t g;
            double p[2];
            box_pcg_lattice_candidate(&lat, ix, iz, p);
            if (p[0] < r[0] || p[1] < r[1] || p[0] >= r[2] || p[1] >= r[3] ||
                !box_pcg_inside(ev, elem->in, p[0], p[1]))
            {
                continue;
            }

            int32_t outcome = box_pcg_scatter_accept(ev, prod, &lat, ix, iz, p, &point, &g);
            point.in = elem->in;
            if (box_pcg_owned(ev, p[0], p[1])) {
                box_pcg_count(&ev->stats, outcome);
            }

            if (outcome == BOX_PCG_KEPT) {
                box_pcg_emit(ev, prod, &prod->emit, &point, &g);
            }
        }
    }

done:
    return;
}

/** Derive points around a point within a radius and hand them on.
 *
 * @param ev The evaluation
 * @param prod The cluster
 * @param elem The point
 */
static void box_pcg_cluster(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem)
{
    uint32_t salt = 16u * (uint32_t)prod->index;
    int32_t lo = prod->count_min, hi = prod->count_max > lo ? prod->count_max : lo, k;
    int32_t n = lo + (int32_t)(box_pcg_random(elem, BOX_PCG_SALT_COUNT + salt) *
        (double)(hi - lo + 1));
    n = n > hi ? hi : n;
    for (k = 0; k < n && !elem->region; k ++) {
        box_pcg_elem_t child = {
            .id = box_pcg_hash(elem->id, (uint64_t)prod->index, (uint64_t)k + 1),
            .origin = elem->origin, .rank = elem->rank, .in = elem->in
        };
        box_pcg_sample_t g;
        double a = box_pcg_random(&child, BOX_PCG_SALT_ANGLE) * 2.0 * GLM_PI;
        double r = (double)prod->radius * sqrt(box_pcg_random(&child, BOX_PCG_SALT_RADIUS));
        child.x = elem->x + r * cos(a);
        child.z = elem->z + r * sin(a);
        if (!box_pcg_inside(ev, elem->in, child.x, child.z)) {
            continue;
        }

        box_pcg_sample(&ev->ground, child.x, child.z, &g);
        if (box_pcg_when_keep(ev, prod, &child, &g) != BOX_PCG_KEPT)
        {
            continue;
        }

        box_pcg_emit(ev, prod, &prod->emit, &child, &g);
    }
}

/** Hand an element to one of the options of a choice, by weight.
 *
 * @param ev The evaluation
 * @param prod The choice
 * @param elem The element
 * @param g The ground under a point, NULL for a region
 */
static void box_pcg_choice(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem,
    box_pcg_sample_t *g)
{
    uint32_t salt = BOX_PCG_SALT_CHOICE + 16u * (uint32_t)prod->index;
    float r = (float)box_pcg_random(elem, salt) * prod->option_weight;
    int32_t pick = -1, i;
    for (i = 0; i < prod->option_count; i ++) {
        pick = i;
        r -= prod->weights[i];
        if (r < 0) {
            break;
        }
    }

    box_pcg_elem_t next = *elem;
    if (pick < 0 || (g && box_pcg_when_keep(ev, prod, &next, g) != BOX_PCG_KEPT)) {
        goto done;
    }

    next.id = box_pcg_hash(elem->id, (uint64_t)prod->index, 1);
    next.cell = false;
    box_pcg_emit(ev, prod, &prod->options[pick], &next, g);

done:
    return;
}

/** Run a production on an element. The layout stage runs only the productions of the layout,
 * the dressing stage all but the grades and stamps. An evaluation for a group skips the other
 * groups of its stratum, which it does not read.
 *
 * @param ev The evaluation
 * @param prod The production
 * @param elem The element
 * @param g The ground under a point, NULL for a region
 */
static void box_pcg_run_prod(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem,
    box_pcg_sample_t *g)
{
    box_pcg_elem_t cur = *elem;
    bool other = ev->group >= 0 && prod->group >= 0 && prod->group != ev->group &&
        prod->stratum == ev->limit - 1;
    box_pcg_op_t op = prod->broken || prod->stratum >= ev->limit || other
        ? BoxPcgNone : prod->op;
    int32_t gate = ev->gate;
    if ((ev->stage == BOX_PCG_LAYOUT && !prod->layout) ||
        (ev->stage == BOX_PCG_DRESSING && (op == BoxPcgGrade || op == BoxPcgStamp)) ||
        (ev->stage == BOX_PCG_REGIONS && (op == BoxPcgScatter || op == BoxPcgCluster)))
    {
        op = BoxPcgNone;
    }

    if (ev->stage == BOX_PCG_REGIONS && prod->op == BoxPcgScatter && op == BoxPcgNone &&
        !prod->broken && prod->stratum < ev->limit && !other && elem->region && ev->scatters)
    {
        box_pcg_scatter_t *sc = ecs_vec_append_t(NULL, ev->scatters, box_pcg_scatter_t);
        *sc = (box_pcg_scatter_t){ .id = elem->id, .prod = (int32_t)(prod -
            ecs_vec_first_t(&ev->program->prods, box_pcg_prod_t)), .gate = ev->gate,
            .seed = prod->fixed_seed ? (uint32_t)prod->seed :
                (uint32_t)box_pcg_hash(elem->id, (uint64_t)prod->index, 0) ^ (uint32_t)prod->seed };
        box_pcg_region_get(ev, elem->in, &sc->region);
    }

    switch (op) {

    case BoxPcgScatter:
        box_pcg_scatter(ev, prod, elem);
        break;
    case BoxPcgCluster:
        box_pcg_cluster(ev, prod, elem);
        break;
    case BoxPcgChoice:
        box_pcg_choice(ev, prod, elem, g);
        break;
    case BoxPcgPlace:
        if (elem->region || (g && box_pcg_when_keep(ev, prod, &cur, g) == BOX_PCG_KEPT)) {
            box_pcg_place_point(ev, prod, &prod->place, prod->fit, &cur, g);
        }

        break;
    case BoxPcgBand:
        box_pcg_band(ev, prod, elem);
        break;
    case BoxPcgAlong:
        box_pcg_edges(ev, prod, elem);
        break;
    case BoxPcgLots:
        box_pcg_lots(ev, prod, elem);
        break;
    case BoxPcgSplit:
        box_pcg_split(ev, prod, elem);
        break;
    case BoxPcgInset:
        box_pcg_inset(ev, prod, elem);
        break;
    case BoxPcgStamp:
    case BoxPcgGrade:
        box_pcg_emit_terrain(ev, prod, elem);
        break;
    default:
        break;
    }

    ev->gate = gate;
}

/** Run the productions of a rule on an element, in order.
 *
 * @param ev The evaluation
 * @param rule Index of the rule
 * @param elem The element
 * @param g The ground under a point, NULL for a region
 */
static void box_pcg_run_rule(
    box_pcg_eval_t *ev,
    int32_t rule,
    const box_pcg_elem_t *elem,
    box_pcg_sample_t *g)
{
    const box_pcg_rule_t *r = ecs_vec_get_t(&ev->program->rules, box_pcg_rule_t, rule);
    const box_pcg_prod_t *prods = ecs_vec_first_t(&ev->program->prods, box_pcg_prod_t);
    int32_t i;
    if (ev->depth >= BOX_PCG_DEPTH) {
        goto done;
    }

    ev->depth ++;
    for (i = 0; i < r->count; i ++) {
        box_pcg_run_prod(ev, &prods[r->first + i], elem, g);
    }

    ev->depth --;
done:
    return;
}

void box_pcg_eval_run(
    box_pcg_eval_t *ev,
    int32_t seed)
{
    const int32_t *starts = ecs_vec_first_t(&ev->program->starts, int32_t);
    int32_t i, count = ecs_vec_count(&ev->program->starts);
    for (i = 0; i < count; i ++) {
        const box_pcg_rule_t *r = ecs_vec_get_t(&ev->program->rules, box_pcg_rule_t,
            starts[i]);
        box_pcg_elem_t region = {
            .id = box_pcg_hash((uint64_t)(uint32_t)seed, r->key, 0), .region = true
        };
        box_pcg_run_rule(ev, starts[i], &region, NULL);
    }
}

/** Order placements by id.
 *
 * @param a A box_pcg_placement_t
 * @param b A box_pcg_placement_t
 * @return Their order
 */
static int box_pcg_placement_cmp(
    const void *a,
    const void *b)
{
    const box_pcg_placement_t *pa = a, *pb = b;

    return (pa->id > pb->id) - (pa->id < pb->id);
}

void box_pcg_placements_sort(
    ecs_vec_t *placements)
{
    if (ecs_vec_count(placements) > 1) {
        qsort(ecs_vec_first(placements), (size_t)ecs_vec_count(placements),
            sizeof(box_pcg_placement_t), box_pcg_placement_cmp);
    }
}
