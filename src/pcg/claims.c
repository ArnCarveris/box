/**
 * @file pcg/claims.c
 * @brief Resolve competing claims and apply clearance and support constraints.
 */

#include "model.h"
#include <math.h>
#include <float.h>
#include <stdlib.h>
#include <string.h>

/** Result of resolving a claim against earlier claims */
typedef struct pcg_decision_t {
    PcgClaimed result;          /**< Published claim state */
    float slide;                /**< Displacement along the claim axis */
    ecs_entity_t merged;        /**< Claim merged with this one */
    float merged_width, merged_slide; /**< Width and displacement after the merge */
} pcg_decision_t;

/** Last resolved claim and the space it occupies */
struct pcg_claim_state_t {
    pcg_decision_t decision;    /**< Result of the last conflict check */
    pcg_extent_t space;         /**< Bounds affected by changes to the claim */
    int index, slot;            /**< Claim order and spatial index slot */
    float reach;                /**< Distance at which changes can affect the claim */
    PcgOccupied occupied;       /**< Reserved volume */
    bool expanded;              /**< Whether the reservation grew after a merge */
};

ECS_COMPONENT_DECLARE(PcgPlumbState);
ECS_TAG_DECLARE(PcgHidden);

bool pcg_blocked(
    const ecs_world_t *w,
    const pcg_changes_t *s,
    ecs_entity_t e)
{
    bool result = true;
    for (; e; e = ecs_get_parent(w, e)) {
        if (ecs_map_get(&s->blocked, e)) {
            goto done;
        }
    }

    result = false;
done:
    return result;
}

/** Propagate a clearance decision through a subtree.
 *
 * @param w The world
 * @param s Model dependencies and changes
 * @param e Entity to inspect
 * @param blocked Whether clearance is blocked
 * @param changed Changed inputs
 */
static void pcg_visibility(
    ecs_world_t *w,
    const pcg_changes_t *s,
    ecs_entity_t e,
    bool blocked,
    ecs_map_t *changed)
{
    blocked |= ecs_map_get(&s->blocked, e) != NULL;
    if ((blocked && !ecs_has_id(w, e, EcsDisabled)) ||
        (!blocked && ecs_has_id(w, e, PcgHidden))) {
        *ecs_map_ensure(changed, e) = blocked;
    }

    ecs_iter_t children = ecs_children(w, e);
    while (ecs_children_next(&children)) {
        for (int i = 0; i < children.count; i++) {
            pcg_visibility(w, s, children.entities[i], blocked, changed);
        }
    }
}

/** Check clearance against cached shapes of a type.
 *
 * @param w The world
 * @param changes Model dependencies and changes
 * @param sets Cached sets of obstacles
 * @param type Component type
 * @param owner Owner of the output
 * @param p Position and heading
 * @param radius Search radius
 * @return True if a nearby shape blocks the point
 */
static bool pcg_clear_blocked(
    ecs_world_t *w,
    pcg_changes_t *changes,
    ecs_map_t *sets,
    ecs_entity_t type,
    ecs_entity_t owner,
    pcg_pose_t p,
    float radius)
{
    bool result = true;
    ecs_vec_t *bounds = ecs_map_get_deref(sets, ecs_vec_t, type);
    if (!bounds) {
        bounds = ecs_map_ensure_alloc_t(sets, ecs_vec_t, type);
        ecs_vec_t entities = pcg_instances(w, type);
        ecs_vec_init_t(NULL, bounds, pcg_shape_t, ecs_vec_count(&entities));
        for (int i = 0; i < ecs_vec_count(&entities); i++) {
            ecs_entity_t e = *ecs_vec_get_t(&entities, ecs_entity_t, i);
            *ecs_vec_append_t(NULL, bounds, pcg_shape_t) =
                *pcg_target_shape(w, changes, e, type);
        }

        ecs_vec_fini_t(NULL, &entities, ecs_entity_t);
    }

    const pcg_shape_t *shapes = ecs_vec_first(bounds);
    for (int i = 0; i < ecs_vec_count(bounds); i++) {
        const pcg_shape_t *s = &shapes[i];
        if (!s->path && ecs_vec_count(&s->lines) &&
            (p.x < s->minx - radius || p.x > s->maxx + radius ||
             p.z < s->minz - radius || p.z > s->maxz + radius)) {
            continue;
        }

        if (pcg_near_shape(w, s, p.x, p.z).distance <= radius &&
            !pcg_under(w, owner, s->e) && !pcg_under(w, s->e, owner)) {
            goto done;
        }
    }

    result = false;
done:
    return result;
}

void pcg_clear(
    ecs_world_t *w,
    pcg_changes_t *changes)
{
    ecs_map_t sets;
    ecs_map_init(&sets, NULL);
    ecs_iter_t it = ecs_each(w, PcgClear);
    while (ecs_each_next(&it)) {
        if (ecs_table_has_id(w, it.table, EcsPrefab)) {
            continue;
        }

        const PcgClear *c = ecs_field(&it, PcgClear, 0);
        for (int i = 0; i < it.count; i++) {
            ecs_entity_t e = it.entities[i];
            pcg_pose_t p = pcg_pose(w, e);
            if (pcg_dirty(changes, e) ||
                pcg_affected(changes, p, c[i].radius, c[i].types, 8)) {
                bool blocked = ecs_map_get(&changes->blocked, e) != NULL;
                ecs_map_remove(&changes->blocked, e);
                for (int j = 0; j < 8 && c[i].types[j]; j++) {
                    if (pcg_clear_blocked(w, changes, &sets, c[i].types[j], e, p, c[i].radius)) {
                        ecs_map_ensure(&changes->blocked, e);
                        break;
                    }
                }

                if (blocked != (ecs_map_get(&changes->blocked, e) != NULL)) {
                    ecs_map_ensure(&changes->visibility, e);
                }
            }
        }
    }

    ecs_map_iter_t iter = ecs_map_iter(&sets);
    while (ecs_map_next(&iter)) {
        ecs_vec_fini_t(NULL, ecs_map_ptr(&iter), pcg_shape_t);
        ecs_os_free(ecs_map_ptr(&iter));
    }

    ecs_map_fini(&sets);
    if (!ecs_map_count(&changes->visibility)) {
        goto done;
    }

    ecs_map_t changed;
    ecs_map_init(&changed, NULL);
    iter = ecs_map_iter(&changes->visibility);
    while (ecs_map_next(&iter)) {
        ecs_entity_t e = ecs_map_key(&iter);
        if (ecs_is_alive(w, e)) {
            pcg_visibility(w, changes, e, pcg_blocked(w, changes, ecs_get_parent(w, e)), &changed);
        }
    }

    ecs_map_clear(&changes->visibility);
    iter = ecs_map_iter(&changed);
    while (ecs_map_next(&iter)) {
        ecs_entity_t e = ecs_map_key(&iter);
        if (ecs_map_value(&iter)) {
            ecs_add_id(w, e, PcgHidden);
            ecs_add_id(w, e, EcsDisabled);
        } else {
            ecs_remove_id(w, e, EcsDisabled);
            ecs_remove_id(w, e, PcgHidden);
        }
    }

    ecs_map_fini(&changed);
done:
    return;
}

float pcg_roof_surface(
    const ecs_world_t *w,
    ecs_entity_t e,
    float x,
    float z)
{
    float result = 0;
    const Shell *shell = ecs_get(w, e, Shell);
    if (!shell || !shell->roof || !ecs_is_alive(w, shell->roof)) {
        goto done;
    }

    const Roof *roof = ecs_get(w, shell->roof, Roof);
    pcg_pose_t local = pcg_local(pcg_pose(w, e), (pcg_pose_t){ .x = x, .z = z });
    result = roof ? box_roof_height(roof, local.x, local.z) : 0;
done:
    return result;
}

void pcg_plumb(
    ecs_world_t *w,
    pcg_changes_t *changes)
{
    ecs_vec_t list = pcg_entities(w, ecs_id(Plumb));
    for (int i = 0; i < ecs_vec_count(&list); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&list, ecs_entity_t, i);
        const Plumb *pl = ecs_get(w, e, Plumb);
        const Position *pos = ecs_get(w, e, Position);
        const Box *b = ecs_get(w, e, Box);
        const Cylinder *c = ecs_get(w, e, Cylinder);
        const Stairs *s = ecs_get(w, e, Stairs);
        const PcgPlumbState *old = ecs_get(w, e, PcgPlumbState);
        Position v = pos ? *pos : (Position){ 0 };
        float height = b ? b->y : c ? c->length : s ? s->y : 0;
        PcgPlumbState st = { .y = old && old->applied == v.y ? old->y : v.y,
            .height = old && old->extent == height ? old->height : height };
        pcg_pose_t p = pcg_world_pose(w, ecs_get_parent(w, e),
            (pcg_pose_t){ .x = v.x, .y = st.y, .z = v.z });
        if (old && !pcg_dirty(changes, e) && !pcg_affected(changes, p, 0, pl->types, 4)) {
            continue;
        }

        PcgGroundSamples *samples = ecs_singleton_get_mut(w, PcgGroundSamples);
        samples->owner = e;
        samples->producer = PcgRenewGround;
        *ecs_map_ensure(&changes->renewed, e) |= PcgRenewGround;
        float floor = pcg_surface(w, e, p);
        samples->owner = samples->producer = 0;
        float top = p.y + st.height / 2;
        for (int k = 0; k < 4 && pl->types[k]; k++) {
            ecs_vec_t targets = pcg_instances(w, pl->types[k]);
            for (int j = 0; j < ecs_vec_count(&targets); j++) {
                ecs_entity_t target = *ecs_vec_get_t(&targets, ecs_entity_t, j);
                if (pcg_under(w, e, target) || pcg_under(w, target, e)) {
                    continue;
                }

                const pcg_shape_t *shape = pcg_target_shape(w, changes, target, pl->types[k]);
                PcgNear q = pcg_near_shape(w, shape, p.x, p.z);
                if (q.distance <= 0) {
                    float y = q.top + pcg_roof_surface(w, target, p.x, p.z);
                    if (y <= top && y > floor) {
                        floor = y;
                    }
                }
            }

            ecs_vec_fini_t(NULL, &targets, ecs_entity_t);
        }

        st.extent = pl->move ? st.height : fmaxf(st.height, top - floor);
        st.applied =
            pl->move ? st.y + (floor - p.y) + st.height / 2 : st.y + (st.height - st.extent) / 2;
        if (st.extent != height) {
            if (b) {
                ecs_get_mut(w, e, Box)->y = st.extent;
                ecs_modified(w, e, Box);
            } else if (c) {
                ecs_get_mut(w, e, Cylinder)->length = st.extent;
                ecs_modified(w, e, Cylinder);
            } else if (s) {
                ecs_get_mut(w, e, Stairs)->y = st.extent;
                ecs_modified(w, e, Stairs);
            }
        }

        if (v.y != st.applied) {
            v.y = st.applied;
            ecs_set_ptr(w, e, Position, &v);
        }

        ecs_set_ptr(w, e, PcgPlumbState, &st);
    }

    ecs_vec_fini_t(NULL, &list, ecs_entity_t);
}

/** Check a claim against the shapes it must avoid.
 *
 * @param w The world
 * @param x Claim to test
 * @param bounds Bounds of nearby obstacles
 * @return True when the claim clears every obstacle
 */
static bool pcg_avoids(
    ecs_world_t *w,
    pcg_claim_t *x,
    const ecs_vec_t *bounds)
{
    bool value = false;
    pcg_pose_t p = pcg_transform(x->pose, (pcg_pose_t){ .x = x->slide });
    const PcgClaim *c = &x->c;
    float half = x->result.width * 0.5f;
    if (c->avoid & AvoidSlope) {
        float a = pcg_surface(w, x->e, pcg_transform(p, (pcg_pose_t){ .x = half }));
        float b = pcg_surface(w, x->e, pcg_transform(p, (pcg_pose_t){ .x = -half }));
        if (fabsf(a - b) > half) {
            goto done;
        }
    }

    for (int i = 0; i < ecs_vec_count(bounds); i++) {
        const pcg_shape_t *s = ecs_vec_get_t(bounds, pcg_shape_t, i);
        if (!(c->avoid & (s->path ? AvoidStreets : AvoidVolumes))) {
            continue;
        }

        float width = half + (s->path ? 0 : c->pad[0]);
        float depth = c->size[2] * 0.5f;
        float r = width + depth + (s->path ? s->width : s->overhang);
        if (p.x + r < s->minx || p.x - r > s->maxx || p.z + r < s->minz || p.z - r > s->maxz ||
            pcg_under(w, x->e, s->e) || pcg_under(w, s->e, x->e)) {
            continue;
        }

        for (int j = -1; j <= 1; j++) {
            pcg_pose_t at = pcg_transform(p, (pcg_pose_t){ .x = width * j });
            PcgNear q = pcg_near_shape(w, s, at.x, at.z);
            if (q.distance >= depth + s->overhang) {
                continue;
            }

            if (s->path) {
                goto done;
            }

            float bottom = p.y - c->size[1] / 2, top = p.y + c->size[1] / 2;
            if (q.distance < depth && top > q.bottom && bottom < q.top) {
                goto done;
            }

            const Shell *shell = ecs_get(w, s->e, Shell);
            const Roof *roof = shell && shell->roof && ecs_is_alive(w, shell->roof)
                ? ecs_get(w, shell->roof, Roof) : NULL;
            if (roof) {
                float surface = q.top + pcg_roof_surface(w, s->e, at.x, at.z);
                float low = q.distance < depth ? q.bottom : surface;
                if (top > low && bottom < surface + roof->thickness) {
                    goto done;
                }
            }
        }
    }

    value = true;
done:
    return value;
}

void pcg_bounds(
    ecs_world_t *w,
    pcg_changes_t *changes,
    ecs_vec_t *out,
    ecs_entity_t type)
{
    ecs_vec_t list = pcg_instances(w, type);
    for (int i = 0; i < ecs_vec_count(&list); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&list, ecs_entity_t, i);
        if (type == ecs_id(TerrainArea) &&
            (!ecs_has(w, e, Path3D) || ecs_has(w, e, TerrainWater))) {
            continue;
        }

        *ecs_vec_append_t(NULL, out, pcg_shape_t) = *pcg_target_shape(w, changes, e, type);
    }

    ecs_vec_fini_t(NULL, &list, ecs_entity_t);
}

/** Order claims by tier, priority, source and entity.
 *
 * @param a Claim to compare
 * @param b Claim to compare
 * @return Comparison order
 */
static int pcg_claim_order(
    const void *a,
    const void *b)
{
    int result;
    const pcg_claim_t *x = a, *y = b;
    if (x->tier != y->tier) {
        result = x->tier < y->tier ? -1 : 1;
        goto done;
    }

    if (x->c.priority != y->c.priority) {
        result = x->c.priority > y->c.priority ? -1 : 1;
        goto done;
    }

    if (x->source != y->source) {
        result = x->source < y->source ? -1 : 1;
        goto done;
    }

    result = (x->e > y->e) - (x->e < y->e);
done:
    return result;
}

/** Test the overlap of two oriented claims.
 *
 * @param w The world
 * @param a Claim to test
 * @param b Claim to test
 * @return Whether the claims conflict
 */
static bool pcg_conflict(
    ecs_world_t *w,
    pcg_claim_t *a,
    pcg_claim_t *b)
{
    bool value = false;
    if (!b->result.width || a->c.group != b->c.group ||
        fabsf(a->pose.x - b->pose.x) + fabsf(a->pose.z - b->pose.z) >
            2 * (a->result.width + b->result.width + a->c.size[2] + b->c.size[2] + a->c.pad[0] +
                    b->c.pad[0] + fabsf(a->slide) + fabsf(b->slide)) ||
        pcg_under(w, a->e, b->e) || pcg_under(w, b->e, a->e)) {
        goto done;
    }

    pcg_pose_t q = pcg_local(b->pose, pcg_transform(a->pose, (pcg_pose_t){ .x = a->slide }));
    float ax = a->result.width * 0.5f + a->c.pad[0], az = a->c.size[2] * 0.5f;
    float bx = b->result.width * 0.5f + b->c.pad[0], bz = b->c.size[2] * 0.5f;
    float x = q.x - b->slide, z = q.z;
    float c = cosf(q.yaw), s = sinf(q.yaw);
    float ac = fabsf(c), as = fabsf(s);
    value = fabsf(q.y) < (a->result.height + b->result.height) * 0.5f + a->c.pad[1] + b->c.pad[1] &&
        fabsf(x) < bx + ac * ax + as * az &&
        fabsf(z) < bz + as * ax + ac * az + 0.001f &&
        fabsf(x*c - z*s) < ax + ac * bx + as * bz &&
        fabsf(x*s + z*c) < az + as * bx + ac * bz + 0.001f;
done:
    return value;
}

/** Search for the earliest conflicting claim in the spatial index */
typedef struct pcg_claim_query_t {
    ecs_world_t *world;         /**< World of the claimants */
    pcg_claim_t *claims;        /**< Claims in evaluation order */
    pcg_claim_t *candidate;     /**< Claim being tested */
    const int *indices;         /**< Map of spatial entries to claim indices */
    int first;                  /**< Earliest conflict found so far */
} pcg_claim_query_t;

/** Check a spatial index candidate for a claim conflict.
 *
 * @param item Spatial index entry
 * @param ctx Callback context
 * @return Whether to continue traversal
 */
static bool pcg_claim_visit(
    int32_t item,
    void *ctx)
{
    pcg_claim_query_t *q = ctx;
    int i = q->indices[item];
    if (i < q->first && pcg_conflict(q->world, q->candidate, &q->claims[i])) {
        q->first = i;
    }

    return q->first != 0;
}

/** Compute the bounds used to index an occupied claim.
 *
 * @param x Claim to test
 * @param lo Lower bounds
 * @param hi Upper bounds
 */
static void pcg_claim_bounds(
    const pcg_claim_t *x,
    vec3 lo,
    vec3 hi)
{
    float r = fabsf(x->result.width * 0.5f + x->c.pad[0]) +
        fabsf(x->c.size[2]) * 0.5f + fabsf(x->slide) + 0.001f;
    float h = fabsf(x->result.height * 0.5f + x->c.pad[1]) + 0.001f;
    glm_vec3_copy((vec3){ x->pose.x - r, x->pose.y - h, x->pose.z - r }, lo);
    glm_vec3_copy((vec3){ x->pose.x + r, x->pose.y + h, x->pose.z + r }, hi);
}

/** Find a conflicting claim in the occupancy tree.
 *
 * @param w The world
 * @param s Model dependencies and changes
 * @param claims Claim to test
 * @param i Index of the claim under consideration
 * @return Index of the conflict or -1
 */
static int pcg_claim_hit(
    ecs_world_t *w,
    const pcg_changes_t *s,
    pcg_claim_t *claims,
    int i)
{
    pcg_claim_query_t q = { w, claims, &claims[i], ecs_vec_first(&s->claim_indices), i };
    vec3 lo, hi;
    pcg_claim_bounds(q.candidate, lo, hi);
    box_bvh_overlap(&s->occupied, lo, hi, pcg_claim_visit, &q);

    return q.first;
}

/** Allocate an index for an occupied claim.
 *
 * @param s Model dependencies and changes
 * @return Slot index
 */
static int pcg_claim_slot(
    pcg_changes_t *s)
{
    int slot = s->free_claim;
    if (slot < 0) {
        slot = ecs_vec_count(&s->claim_indices);
        ecs_vec_append_t(NULL, &s->claim_indices, int);
    } else {
        s->free_claim = *ecs_vec_get_t(&s->claim_indices, int, slot);
    }

    return slot;
}

/** Record the previous footprint of a changed claim.
 *
 * @param changed Changed inputs
 * @param state Persistent state of the claim
 */
static void pcg_claim_impact(
    ecs_vec_t *changed,
    const pcg_claim_state_t *state)
{
    if (state->decision.result.width || state->decision.merged) {
        *ecs_vec_append_t(NULL, changed, pcg_extent_t) = state->space;
    }
}

/** Remove stale claims and invalidate their former neighbors.
 *
 * @param w The world
 * @param changes Model dependencies and changes
 * @param changed Changed inputs
 */
static void pcg_claim_expire(
    ecs_world_t *w,
    pcg_changes_t *changes,
    ecs_vec_t *changed)
{
    ecs_vec_t *order = &changes->ordered_claims;
    pcg_claim_t *a = ecs_vec_first(order);
    int keep = 0;
    for (int i = 0; i < ecs_vec_count(order); i++) {
        if (a[i].seen) {
            if (keep != i) {
                a[keep] = a[i];
            }

            keep++;
            continue;
        }

        pcg_claim_state_t *state = a[i].state;
        int slot = state->slot;
        if (box_bvh_has(&changes->occupied, slot)) {
            box_bvh_remove(&changes->occupied, slot);
        }

        *ecs_vec_get_t(&changes->claim_indices, int, slot) = changes->free_claim;
        changes->free_claim = slot;
        pcg_claim_impact(changed, state);
        if (state->occupied.width) {
            pcg_occupancy_impact(changes, &state->occupied);
        }

        ecs_entity_t e = a[i].e;
        ecs_map_remove_free(&changes->claims, e);
        *ecs_map_ensure(&changes->renewed, e) |= PcgRenewClaim;
        if (ecs_is_alive(w, e)) {
            ecs_remove(w, e, PcgOccupied);
        }
    }

    ecs_vec_set_count_t(NULL, order, pcg_claim_t, keep);
}

/** Check whether a claim needs to be solved again.
 *
 * @param changes Model dependencies and changes
 * @param changed Changed inputs
 * @param x Claim to test
 * @return Whether the decision is stale
 */
static bool pcg_claim_affected(
    const pcg_changes_t *changes,
    const ecs_vec_t *changed,
    const pcg_claim_t *x)
{
    bool result = true;
    if (x->dirty) {
        goto done;
    }

    float reach = x->state->reach;
    const pcg_extent_t *boxes = ecs_vec_first(changed);
    for (int i = 0; i < ecs_vec_count(changed); i++) {
        if (boxes[i].type == x->c.group && pcg_overlaps(&boxes[i], x->pose, reach)) {
            goto done;
        }
    }

    ecs_entity_t types[2];
    int n = 0;
    if (x->c.avoid & AvoidVolumes) {
        types[n++] = ecs_id(PcgRegion);
    }

    if (x->c.avoid & AvoidStreets) {
        types[n++] = ecs_id(TerrainArea);
    }

    result = n && pcg_affected(changes, x->pose, reach, types, n);
done:
    return result;
}

/** Solve a claim against earlier claims and exclusion shapes.
 *
 * @param w The world
 * @param changes Model dependencies and changes
 * @param bounds Bounds of nearby obstacles
 * @param a Claims in evaluation order
 * @param i Index of the claim under consideration
 */
static void pcg_claim_solve(
    ecs_world_t *w,
    const pcg_changes_t *changes,
    const ecs_vec_t *bounds,
    pcg_claim_t *a,
    int i)
{
    pcg_claim_t *x = &a[i];
    PcgClaim *c = &x->c;
    pcg_claim_state_t *state = x->state;
    x->result = (PcgClaimed){ c->size[0], c->size[1], 0 };
    if (c->snap > 0) {
        float best = c->snap;
        for (int j = 0; j < i; j++) {
            if (!a[j].result.width || a[j].c.group != c->group) {
                continue;
            }

            pcg_pose_t q = pcg_local(x->pose, a[j].pose);
            if (fabsf(q.x) < best && fabsf(q.z) < c->size[2] / 2 && fabsf(q.yaw) < 0.05f) {
                best = fabsf(q.x);
                x->slide = q.x + a[j].slide;
            }
        }
    }

    float snap = x->slide;
    state->reach = fabsf(c->size[0]) * 0.5f + fabsf(c->size[2]) * 0.5f +
        fabsf(c->pad[0]) + fabsf(snap) + c->slide + c->snap + 8 * c->grow + 0.002f;
    bool won = c->force;
    for (int step = 0; !won && step <= 2 * ceilf(c->slide / 0.05f); step++) {
        x->slide = snap + (step % 2 ? -1 : 1) * fminf(c->slide, ((step + 1) / 2) * 0.05f);
        if (c->avoid && !pcg_avoids(w, x, bounds)) {
            continue;
        }

        int j = pcg_claim_hit(w, changes, a, i);
        won = j == i;
        if (!won) {
            pcg_claim_t *b = a + j;
            pcg_pose_t q = pcg_local(b->pose, x->pose);
            float center = q.x + x->slide;
            if (c->merge > 0 && b->c.merge > 0 && fabsf(q.y) < c->merge &&
                fabsf(q.yaw) < 0.02f &&
                fabsf(center - b->slide) < (b->result.width + x->result.width) / 2 + c->merge) {
                float lo = fminf(b->slide - b->result.width / 2, center - x->result.width / 2);
                float hi = fmaxf(b->slide + b->result.width / 2, center + x->result.width / 2);
                b->result.width = hi - lo;
                b->slide = (hi + lo) / 2;
                state->decision.merged = b->e;
                state->decision.merged_width = b->result.width;
                state->decision.merged_slide = b->slide;
                c->slide = 0;
            }
        }
    }

    if (!won) {
        x->result.width = 0;
        goto done;
    }

    ecs_entity_t host = ecs_get_parent(w, x->e);
    while (host && (c->wrap || c->grow > 0) && !ecs_has(w, host, Shell)) {
        host = ecs_get_parent(w, host);
    }

    const Shell *shell = host ? ecs_get(w, host, Shell) : NULL;
    float limit = FLT_MAX;
    if (shell && !shell->round && (c->wrap || c->grow > 0)) {
        pcg_pose_t p = pcg_local(pcg_pose(w, host), x->pose);
        for (int k = 0; k < ecs_vec_count(&shell->footprint); k++) {
            PcgEdge edge = box_pcg_edge(&shell->footprint, k);
            if (cosf(p.yaw - edge.yaw) > 0.99f) {
                float u = (p.x - edge.start[0]) * cosf(edge.yaw) -
                          (p.z - edge.start[2]) * sinf(edge.yaw) + x->slide;
                limit = fminf(u, edge.length - u);
                if (c->wrap && limit < x->result.width / 2) {
                    x->result.wrap_width =
                        fminf(x->result.width / 2, x->result.width / 2 - limit);
                    x->result.width -= x->result.wrap_width;
                    x->slide += (u > edge.length / 2 ? -1 : 1) * x->result.wrap_width / 2;
                }
            }
        }
    }

    if (c->grow > 0) {
        for (int k = 1; k < 16 && x->result.width + c->grow <= 2 * limit; k++) {
            x->result.width += c->grow;
            if (pcg_claim_hit(w, changes, a, i) != i) {
                x->result.width -= c->grow;
                break;
            }
        }

        if (!c->force && x->result.width + 1e-5f < c->grow * c->grow_min) {
            x->result.width = 0;
        }
    }
done:
    return;
}

/** Collect active claims and track changes to their inputs.
 *
 * @param w The world
 * @param changes Model dependencies and changes
 * @param changed Changed inputs
 */
static void pcg_claim_collect(
    ecs_world_t *w,
    pcg_changes_t *changes,
    ecs_vec_t *changed)
{
    ecs_vec_t *order = &changes->ordered_claims;
    ecs_iter_t it = ecs_each(w, PcgClaim);
    int n = 0;
    bool reorder = false;
    while (ecs_each_next(&it)) {
        if (ecs_table_has_id(w, it.table, EcsPrefab) ||
            ecs_table_has_id(w, it.table, EcsDisabled)) {
            continue;
        }

        const PcgClaim *claims = ecs_field(&it, PcgClaim, 0);
        n += it.count;
        for (int i = 0; i < it.count; i++) {
            ecs_entity_t e = it.entities[i];
            pcg_claim_state_t *state = ecs_map_get_deref(&changes->claims, pcg_claim_state_t, e);
            bool dirty = !state || pcg_dirty(changes, e);
            pcg_claim_t *x;
            if (!state) {
                state = ecs_map_ensure_alloc_t(&changes->claims, pcg_claim_state_t, e);
                *state = (pcg_claim_state_t){ .slot = pcg_claim_slot(changes) };
                x = ecs_vec_append_t(NULL, order, pcg_claim_t);
                *x = (pcg_claim_t){ .e = e, .state = state };
                reorder = true;
            } else {
                x = ecs_vec_get_t(order, pcg_claim_t, state->index);
                if (dirty) {
                    pcg_claim_impact(changed, state);
                }
            }

            const PcgClaim *c = &claims[i];
            if (dirty) {
                x->pose = pcg_pose(w, e);
                int tier = 0;
                ecs_entity_t source = e;
                for (ecs_entity_t p = e; p; p = ecs_get_parent(w, p)) {
                    const PcgOutput *out = ecs_get(w, p, PcgOutput);
                    if (out) {
                        source = out->owner;
                    }

                    if (p != e) {
                        const PcgClaim *parent = ecs_get(w, p, PcgClaim);
                        tier += parent && parent->group == c->group;
                    }
                }

                reorder |= x->tier != tier || x->source != source;
                x->source = source;
                x->tier = tier;
            }

            reorder |= x->c.priority != c->priority;
            x->c = *c;
            x->dirty = dirty;
            x->seen = true;
            x->slide = 0;
        }
    }

    if (n != ecs_vec_count(order)) {
        pcg_claim_expire(w, changes, changed);
    }

    if (reorder && n > 1) {
        qsort(ecs_vec_first(order), n, sizeof(pcg_claim_t), pcg_claim_order);
    }
}

void pcg_claims(
    ecs_world_t *w,
    pcg_changes_t *changes)
{
    ecs_vec_t changed;
    ecs_vec_init_t(NULL, &changed, pcg_extent_t, 0);
    pcg_claim_collect(w, changes, &changed);
    int n = ecs_vec_count(&changes->ordered_claims);
    pcg_claim_t *a = ecs_vec_first(&changes->ordered_claims);
    ecs_vec_t bounds;
    ecs_vec_init_t(NULL, &bounds, pcg_shape_t, 0);
    int avoid = 0;
    int *indices = ecs_vec_first(&changes->claim_indices);
    for (int i = 0; i < n; i++) {
        a[i].seen = false;
        avoid |= a[i].c.avoid;
        a[i].state->index = i;
        indices[a[i].state->slot] = i;
    }

    if (avoid & AvoidVolumes) {
        pcg_bounds(w, changes, &bounds, ecs_id(PcgRegion));
    }

    if (avoid & AvoidStreets) {
        pcg_bounds(w, changes, &bounds, ecs_id(TerrainArea));
    }

    box_bvh_t *tree = &changes->occupied;
    vec3 min, max;
    for (int i = 0; i < n; i++) {
        pcg_claim_t *x = a + i;
        PcgClaim *c = &x->c;
        pcg_claim_state_t *state = x->state;
        bool refit = state->expanded;
        state->expanded = false;
        pcg_decision_t old = state->decision;
        bool solve = pcg_claim_affected(changes, &changed, x);
        if (!solve && old.merged) {
            const pcg_claim_state_t *target =
                ecs_map_get_deref(&changes->claims, pcg_claim_state_t, old.merged);
            solve = !target || target->index >= i || a[target->index].e != old.merged ||
                !a[target->index].result.width;
        }

        if (solve) {
            state->decision = (pcg_decision_t){ 0 };
            PcgGroundSamples *samples = ecs_singleton_get_mut(w, PcgGroundSamples);
            samples->owner = x->e;
            samples->producer = PcgRenewGround;
            if (x->c.avoid & AvoidSlope) {
                *ecs_map_ensure(&changes->renewed, x->e) |= PcgRenewGround;
            }

            pcg_claim_solve(w, changes, &bounds, a, i);
            samples->owner = samples->producer = 0;
            state->decision.result = x->result;
            state->decision.slide = x->slide;
        } else {
            x->result = old.result;
            x->slide = old.slide;
        }

        pcg_decision_t *decision = &state->decision;
        bool different = x->dirty || memcmp(&old, decision, sizeof(old));
        x->publish = different || refit;
        if (different && !x->dirty && (old.result.width || old.merged)) {
            *ecs_vec_append_t(NULL, &changed, pcg_extent_t) = state->space;
        }

        pcg_claim_t *occupied = x;
        if (decision->merged) {
            pcg_claim_state_t *target =
                ecs_map_get_deref(&changes->claims, pcg_claim_state_t, decision->merged);
            occupied = &a[target->index];
            occupied->publish = true;
            occupied->slide = decision->merged_slide;
            occupied->result.width = decision->merged_width;
            pcg_claim_bounds(occupied, min, max);
            target->expanded = true;
            box_bvh_move(tree, target->slot, min, max);
        }

        if (different && occupied->result.width) {
            pcg_claim_bounds(occupied, min, max);
            state->space = (pcg_extent_t){ occupied->e, c->group, min[0], min[2], max[0], max[2] };
            if (!changes->full) {
                pcg_claim_impact(&changed, state);
            }
        }

        if (different || refit) {
            int slot = state->slot;
            bool present = box_bvh_has(tree, slot);
            if (x->result.width) {
                pcg_claim_bounds(x, min, max);
                if (present) {
                    box_bvh_move(tree, slot, min, max);
                } else {
                    box_bvh_insert(tree, min, max, slot);
                }
            } else if (present) {
                box_bvh_remove(tree, slot);
            }
        }
    }

    for (int i = 0; i < n; i++) {
        if (!a[i].publish || !ecs_is_alive(w, a[i].e)) {
            continue;
        }

        const PcgOccupied *old = ecs_get(w, a[i].e, PcgOccupied);
        if (a[i].result.width > 0) {
            PcgOccupied space = { pcg_transform(a[i].pose, (pcg_pose_t){ .x = a[i].slide }),
                a[i].result.width, a[i].result.height, a[i].c.size[2] };
            bool moved = !old || memcmp(old, &space, sizeof(space));
            if (!moved && !a[i].dirty) {
                continue;
            }

            *ecs_map_ensure(&changes->renewed, a[i].e) |= PcgRenewClaim;
            if (moved) {
                pcg_occupancy_impact(changes, old);
                pcg_occupancy_impact(changes, &space);
                a[i].state->occupied = space;
                ecs_set_ptr(w, a[i].e, PcgOccupied, &space);
            }

            pcg_emit_at(w, a[i].e, 1, a[i].c.emit, (pcg_pose_t){ .x = a[i].slide },
                ecs_id(PcgClaimed), &a[i].result);
        } else if (old) {
            *ecs_map_ensure(&changes->renewed, a[i].e) |= PcgRenewClaim;
            pcg_occupancy_impact(changes, old);
            a[i].state->occupied.width = 0;
            ecs_remove(w, a[i].e, PcgOccupied);
        }
    }

    ecs_vec_fini_t(NULL, &bounds, pcg_shape_t);
    ecs_vec_fini_t(NULL, &changed, pcg_extent_t);
}
