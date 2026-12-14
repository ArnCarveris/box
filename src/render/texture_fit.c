/**
 * @file render/texture_fit.c
 * @brief Keeps the TextureFit of the round shapes, the Arch and the ArchPanel with a MappingFit
 * TextureMapping, and the TextureLengths of the shapes with a MappingObject one, up to date.
 *
 * The shapes whose bounds the shader fits (a Box and the other flat shapes) need no component.
 * A round shape, an Arch with an opening and an ArchPanel get a TextureFit with their repeats. A
 * Lathe, Sweep and other shape whose UVs follow its parameters gets one that keeps its own UVs.
 *
 * A Roof, whose UVs are lengths, gets TextureLengths with a MappingObject.
 */

#include "draw.h"
#include <math.h>
#include <stdlib.h>

/** What a MappingFit does with a shape */
typedef enum box_fit_kind_t {
    BOX_FIT_NONE,       /**< No MappingFit, or no shape */
    BOX_FIT_BOUNDS,     /**< The shader fits the bounds of the shape */
    BOX_FIT_ROUND,      /**< The round shape needs a TextureFit */
    BOX_FIT_FACES,      /**< The Arch or ArchPanel needs a TextureFit with bounds */
    BOX_FIT_OWN         /**< The shape keeps its own UVs */
} box_fit_kind_t;

/** Lengths of a round shape in world units */
typedef struct box_fit_round_t {
    float rx;     /**< Radius along x */
    float rz;     /**< Radius along z */
    float around; /**< Part of the turn around the axis the wall covers, 0..1 */
    float wall;   /**< Length of the wall from its top to its bottom */
    uint8_t caps; /**< box_texture_fit_cap_t */
    bool loop;    /**< The wall closes around the axis */
    bool wall_loop; /**< The wall closes on itself from top to bottom, as the tube of a Torus */
    int32_t facets; /**< Flat facets around the axis, 0 for a smooth shape */
    int32_t stacks; /**< Flat facets along the wall of a faceted shape with more than one, else
                     *   0 */
} box_fit_round_t;

/** Get the repeats that fit a length.
 *
 * @param length The length
 * @param size Length of a repeat
 * @param loop True for a length that closes on itself, which holds at least one repeat
 * @return A whole number of repeats, or the part of a repeat a length under half of size shows
 */
static float box_fit_count(
    float length,
    float size,
    bool loop)
{
    float k = isfinite(length) && length > 0.0f ? length / size : 0.0f;
    float n = rintf(k);

    return n >= 1.0f ? n : loop ? 1.0f : k;
}

/** Get the repeats that fit a faceted length: the divisor of the facets closest to the repeats
 * of the length, so that every repeat ends on an edge between two facets.
 *
 * @param length The length
 * @param size Length of a repeat
 * @param loop True for a length that closes on itself
 * @param facets Number of equal facets along the length, 0 for a smooth length
 * @return The repeats, as box_fit_count for a smooth length or one under half of size
 */
static float box_fit_facets(
    float length,
    float size,
    bool loop,
    int32_t facets)
{
    float result = box_fit_count(length, size, loop);
    float k = length / size, best = 0.0f;
    int32_t d;
    if (facets > 0 && result >= 1.0f && k > 0.0f) {
        for (d = 1; d <= facets; d ++) {
            float off = fabsf(logf((float)d / k));
            if (facets % d == 0 && (best == 0.0f || off < best)) {
                best = off;
                result = (float)d;
            }
        }
    }

    return result;
}

/** Get the segments around the axis a round shape is generated with.
 *
 * @param segments The authored segments
 * @return The segments
 */
static int32_t box_fit_segments(
    int32_t segments)
{
    return segments ? glm_clamp(segments, 3, 512) : 24;
}

/** Get the perimeter of an ellipse, by the second approximation of Ramanujan.
 *
 * @param a A radius
 * @param b The other radius
 * @return The perimeter
 */
static float box_fit_perimeter(
    float a,
    float b)
{
    float h = a + b > 0.0f ? (a - b) * (a - b) / ((a + b) * (a + b)) : 0.0f;

    return GLM_PIf * (a + b) * (1.0f + 3.0f * h / (10.0f + sqrtf(4.0f - 3.0f * h)));
}

/** Get the lengths of the round shape of an entity.
 *
 * @param world The world
 * @param e The entity
 * @param w Lengths of the axes of its world transform
 * @param out Receives the lengths
 * @return Whether the entity has a round shape
 */
static bool box_fit_round(
    const ecs_world_t *world,
    ecs_entity_t e,
    const vec3 w,
    box_fit_round_t *out)
{
    const Cylinder *cylinder = ecs_get(world, e, Cylinder);
    const Cone *cone = ecs_get(world, e, Cone);
    const Frustum *frustum = ecs_get(world, e, Frustum);
    const Tube *tube = ecs_get(world, e, Tube);
    const Capsule *capsule = ecs_get(world, e, Capsule);
    const Sphere *sphere = ecs_get(world, e, Sphere);
    const IcoSphere *ico = ecs_get(world, e, IcoSphere);
    const HemiSphere *hemi = ecs_get(world, e, HemiSphere);
    const Torus *torus = ecs_get(world, e, Torus);
    float mean = 0.5f * (w[0] + w[2]);
    float radius = 0.0f;
    bool result = true;
    *out = (box_fit_round_t){ .around = 1.0f, .loop = true };
    if (cylinder) {
        radius = cylinder->radius;
        out->facets = cylinder->smooth ? 0 : box_fit_segments(cylinder->segments);
        out->wall = cylinder->length * w[1];
        out->caps = BOX_TEXTURE_FIT_TOP | BOX_TEXTURE_FIT_BOTTOM;
    } else if (cone) {
        radius = cone->radius;
        out->facets = cone->smooth ? 0 : box_fit_segments(cone->segments);
        out->wall = hypotf(cone->length * w[1], radius * mean);
        out->caps = BOX_TEXTURE_FIT_BOTTOM;
    } else if (frustum) {
        radius = glm_max(frustum->radius_bottom, frustum->radius_top);
        out->facets = frustum->smooth ? 0 : box_fit_segments(frustum->segments);
        out->wall = hypotf(frustum->length * w[1],
            (frustum->radius_bottom - frustum->radius_top) * mean);
        out->caps = (uint8_t)((frustum->radius_top > 0.0f ? BOX_TEXTURE_FIT_TOP : 0) |
            (frustum->radius_bottom > 0.0f ? BOX_TEXTURE_FIT_BOTTOM : 0));
    } else if (tube) {
        bool full = tube->arc <= 0.0f || tube->arc >= 2.0f * GLM_PIf - 1e-4f;
        radius = tube->radius;
        out->facets = tube->smooth ? 0 : box_fit_segments(tube->segments);
        out->wall = tube->length * w[1];
        out->caps = BOX_TEXTURE_FIT_TOP | BOX_TEXTURE_FIT_BOTTOM;
        out->around = full ? 1.0f : tube->arc / (2.0f * GLM_PIf);
        out->loop = full;
    } else if (capsule) {
        radius = capsule->radius;
        out->facets = capsule->smooth ? 0 : box_fit_segments(capsule->segments);
        out->wall = (glm_max(capsule->length, 0.0f) + 2.0f * radius) * w[1];
    } else if (sphere) {
        radius = sphere->radius;
        out->facets = sphere->smooth ? 0 : box_fit_segments(sphere->segments);
        out->stacks = 2 * out->facets;
        out->wall = 0.5f * box_fit_perimeter(radius * mean, radius * w[1]);
    } else if (ico) {
        radius = ico->radius;
        out->wall = 0.5f * box_fit_perimeter(radius * mean, radius * w[1]);
    } else if (hemi) {
        radius = hemi->radius;
        out->facets = hemi->smooth ? 0 : box_fit_segments(hemi->segments);
        out->stacks = out->facets;
        out->wall = 0.25f * box_fit_perimeter(radius * mean, radius * w[1]);
        out->caps = BOX_TEXTURE_FIT_BOTTOM;
    } else if (torus) {
        radius = torus->radius;
        out->facets = torus->smooth ? 0 : box_fit_segments(torus->segments);
        out->stacks = torus->smooth ? 0 : glm_clamp(torus->rings ? torus->rings : 12, 3, 512);
        out->wall = box_fit_perimeter(torus->tube * mean, torus->tube * w[1]);
        out->wall_loop = true;
    } else {
        result = false;
    }

    out->rx = radius * w[0];
    out->rz = radius * w[2];

    return result;
}

/** Check whether the shader fits the bounds of the shape of an entity: the shapes whose unit
 * mesh spans -0.5 to 0.5 with flat faces, of which an Arch without an opening.
 *
 * @param world The world
 * @param e The entity
 * @return Whether it has such a shape
 */
static bool box_fit_bounds(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    return ecs_has(world, e, Box) || ecs_has(world, e, RoundedBox) || ecs_has(world, e, Quad) ||
        ecs_has(world, e, Triangle) || ecs_has(world, e, RightTriangle) ||
        ecs_has(world, e, TrianglePrism) || ecs_has(world, e, RightTrianglePrism) ||
        ecs_has(world, e, Arch) || ecs_has(world, e, Stairs);
}

/** Get the TextureFit of an Arch with an opening or an ArchPanel. The faces on the sides of its
 * bounds fit the bounds; the others, around the opening of an Arch and along the edge of an
 * ArchPanel, run whole repeats across the depth and along their length.
 *
 * @param world The world
 * @param e The entity
 * @param w Lengths of the axes of its world transform
 * @param size Length of a repeat
 * @param out Receives the TextureFit
 * @return Whether the entity has an Arch with an opening or an ArchPanel
 */
static bool box_fit_faces(
    const ecs_world_t *world,
    ecs_entity_t e,
    const vec3 w,
    float size,
    TextureFit *out)
{
    const Arch *arch = ecs_get(world, e, Arch);
    const ArchPanel *panel = ecs_get(world, e, ArchPanel);
    float length = 0.0f, depth = 0.0f;
    bool loop = false, result = true;
    uint8_t bounds = BOX_TEXTURE_FIT_POS_Z | BOX_TEXTURE_FIT_NEG_Z;
    ArchOpening opening;
    if (arch) {
        result = box_arch_opening(arch, &opening);
        length = box_arch_inner_length(arch, w, &loop);
        depth = arch->z * w[2];
        bounds |= BOX_TEXTURE_FIT_POS_X | BOX_TEXTURE_FIT_NEG_X | BOX_TEXTURE_FIT_POS_Y |
            BOX_TEXTURE_FIT_NEG_Y;
    } else if (panel) {
        length = box_arch_panel_edge_length(panel, w);
        depth = panel->z * w[2];
        bounds |= BOX_TEXTURE_FIT_NEG_Y;
    } else {
        result = false;
    }

    if (result) {
        *out = (TextureFit){
            .wall_u = box_fit_count(depth, size, false),
            .wall_v = box_fit_count(length, size, loop),
            .bounds = bounds
        };
    }

    return result;
}

/** Get what the MappingFit of an entity does with its shape, and the TextureFit of a round one.
 *
 * @param world The world
 * @param e The entity
 * @param out Receives the TextureFit of a BOX_FIT_ROUND or BOX_FIT_FACES shape
 * @return The kind
 */
static box_fit_kind_t box_fit_of(
    const ecs_world_t *world,
    ecs_entity_t e,
    TextureFit *out)
{
    const TextureMapping *mapping = ecs_get(world, e, TextureMapping);
    const WorldTransform *transform = ecs_get(world, e, WorldTransform);
    box_fit_kind_t result = BOX_FIT_NONE;
    box_fit_round_t round;
    vec3 w = { 1.0f, 1.0f, 1.0f };
    float size = 1.0f;
    if (!mapping || mapping->mode != MappingFit || !ecs_has(world, e, ShapeMesh)) {
        goto done;
    }

    size = isfinite(mapping->size) && mapping->size > 0.0f ? mapping->size : 1.0f;
    if (transform) {
        w[0] = glm_vec3_norm(ECS_CONST_CAST(float*, transform->basis[0]));
        w[1] = glm_vec3_norm(ECS_CONST_CAST(float*, transform->basis[1]));
        w[2] = glm_vec3_norm(ECS_CONST_CAST(float*, transform->basis[2]));
    }

    if (box_fit_faces(world, e, w, size, out)) {
        result = BOX_FIT_FACES;
    } else if (box_fit_bounds(world, e)) {
        result = BOX_FIT_BOUNDS;
    } else if (box_fit_round(world, e, w, &round)) {
        *out = (TextureFit){
            .wall_u = box_fit_facets(box_fit_perimeter(round.rx, round.rz) * round.around,
                size, round.loop, round.facets),
            .wall_v = box_fit_facets(round.wall, size, round.wall_loop, round.stacks),
            .cap_u = round.caps ? box_fit_count(2.0f * round.rx, size, false) : 0.0f,
            .cap_v = round.caps ? box_fit_count(2.0f * round.rz, size, false) : 0.0f,
            .caps = round.caps
        };
        result = BOX_FIT_ROUND;
    } else {
        *out = (TextureFit){ .wall_u = 1.0f, .wall_v = 1.0f };
        result = BOX_FIT_OWN;
    }

done:
    return result;
}

/** Give an entity the TextureFit of its shape and mapping, or take the one it has no use for.
 *
 * @param world The world
 * @param stage The stage for the changes
 * @param e The entity
 * @return What its MappingFit does with its shape
 */
static box_fit_kind_t box_fit_update(
    ecs_world_t *world,
    ecs_world_t *stage,
    ecs_entity_t e)
{
    const TextureFit *old = ecs_owns(world, e, TextureFit) ? ecs_get(world, e, TextureFit) : NULL;
    TextureFit fit = {0};
    box_fit_kind_t kind = box_fit_of(world, e, &fit);
    if (kind == BOX_FIT_ROUND || kind == BOX_FIT_FACES || kind == BOX_FIT_OWN) {
        if (!old || old->wall_u != fit.wall_u || old->wall_v != fit.wall_v ||
            old->cap_u != fit.cap_u || old->cap_v != fit.cap_v || old->caps != fit.caps ||
            old->bounds != fit.bounds)
        {
            ecs_set_ptr(stage, e, TextureFit, &fit);
        }
    } else if (old) {
        ecs_remove(stage, e, TextureFit);
    }

    return kind;
}

/** Give an entity TextureLengths when it has a MappingObject TextureMapping and a shape whose
 * UVs are lengths, or take the one it has no use for.
 *
 * @param world The world
 * @param stage The stage for the changes
 * @param e The entity
 */
static void box_lengths_update(
    ecs_world_t *world,
    ecs_world_t *stage,
    ecs_entity_t e)
{
    const TextureMapping *mapping = ecs_get(world, e, TextureMapping);
    bool lengths = mapping && mapping->mode == MappingObject && ecs_has(world, e, Roof);
    if (lengths && !ecs_owns_id(world, e, TextureLengths)) {
        ecs_add_id(stage, e, TextureLengths);
    } else if (!lengths && ecs_owns_id(world, e, TextureLengths)) {
        ecs_remove_id(stage, e, TextureLengths);
    }
}

/** Queue the entities of an observer event for a fit.
 *
 * @param it The iterator of the observer
 */
static void BoxFitOnChange(
    ecs_iter_t *it)
{
    box_render_draws_t *d = it->ctx;
    if (!ecs_is_fini(it->world)) {
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &d->fit_dirty, ecs_entity_t, it->count),
            it->entities, ecs_entity_t, it->count);
    }
}

/** Queue the entities with a TextureFit whose static transform was computed, as their world
 * scale may have changed.
 *
 * @param world The world
 * @param entities The entities
 * @param count Number of entities
 * @param ctx The state
 */
static void box_fit_on_moved(
    ecs_world_t *world,
    const ecs_entity_t *entities,
    int32_t count,
    void *ctx)
{
    box_render_draws_t *d = ctx;
    int32_t i;
    for (i = 0; i < count; i ++) {
        if (ecs_owns(world, entities[i], TextureFit)) {
            *ecs_vec_append_t(NULL, &d->fit_dirty, ecs_entity_t) = entities[i];
        }
    }
}

/** Fit the queued shapes once each, and the shapes with a TextureFit and DynamicTransform, whose
 * world scale may change every frame.
 *
 * @param it The iterator of the system
 */
static void BoxFitRefresh(
    ecs_iter_t *it)
{
    box_render_draws_t *d = it->ctx;
    ecs_entity_t *dirty = ecs_vec_first_t(&d->fit_dirty, ecs_entity_t);
    int32_t i, count = ecs_vec_count(&d->fit_dirty);
    d->stats.fitted = 0;
    if (count > 1) {
        qsort(dirty, (size_t)count, sizeof(ecs_entity_t), box_entity_compare);
    }

    for (i = 0; i < count; i ++) {
        if ((!i || dirty[i] != dirty[i - 1]) && ecs_is_alive(it->world, dirty[i])) {
            box_lengths_update(it->world, it->stage, dirty[i]);
            box_fit_update(it->world, it->stage, dirty[i]);
            d->stats.fitted ++;
        }
    }

    ecs_vec_clear(&d->fit_dirty);
    ecs_iter_t dit = ecs_query_iter(it->world, d->fit_dynamic);
    while (ecs_query_next(&dit)) {
        for (i = 0; i < dit.count; i ++) {
            box_fit_update(it->world, it->stage, dit.entities[i]);
        }

        d->stats.fitted += dit.count;
    }
}

void box_draws_fit_init(
    ecs_world_t *world,
    box_render_draws_t *d)
{
    ecs_vec_init_t(NULL, &d->fit_dirty, ecs_entity_t, 0);
    d->fit_dynamic = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "dynamic.TextureFit" }),
        .terms = {
            { .id = ecs_id(TextureFit), .src.id = EcsSelf, .inout = EcsIn },
            {
                .id = DynamicTransform,
                .src.id = EcsSelf | EcsUp,
                .trav = EcsIsA,
                .inout = EcsInOutNone
            }
        },
        .cache_kind = EcsQueryCacheAuto
    });
    box_draws_observer(world, "FitOnTextureMapping", (ecs_observer_desc_t){
        .query.terms = {{
            .id = ecs_id(TextureMapping),
            .src.id = EcsSelf | EcsUp,
            .trav = EcsIsA
        }},
        .events = { EcsOnSet, EcsOnRemove } }, BoxFitOnChange);
    box_draws_observer(world, "FitOnShapeMesh", (ecs_observer_desc_t){
        .query.terms = {{ .id = ecs_id(ShapeMesh), .src.id = EcsSelf }},
        .events = { EcsOnSet, EcsOnRemove } }, BoxFitOnChange);
    box_draws_observer(world, "FitOnWorldTransform", (ecs_observer_desc_t){
        .query.terms = {
            { .id = ecs_id(WorldTransform) },
            { .id = ecs_id(TextureFit), .src.id = EcsSelf }
        },
        .events = { EcsOnSet } }, BoxFitOnChange);
    box_transform_on_moved(world, box_fit_on_moved, d, NULL);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.TextureFit" }),
        .phase = EcsOnStore,
        .run = BoxFitRefresh,
        .ctx = d
    });
}

void box_draws_fit_fini(
    box_render_draws_t *d)
{
    ecs_vec_fini_t(NULL, &d->fit_dirty, ecs_entity_t);
}
