/**
 * @file pcg/model.c
 * @brief Derive the procedural model and expose its queries to scripts.
 */

#include "model.h"
#include "../std/std.h"
#include <math.h>

/** Transform a local point into the query frame.
 *
 * @param frame Frame of the caller
 * @param local Point in local coordinates
 * @param result Receives the result
 */
static void pcg_world_point(
    pcg_pose_t frame,
    const vec3 local,
    vec3 result)
{
    pcg_pose_t p = pcg_transform(frame, (pcg_pose_t){ local[0], local[1], local[2], 0 });
    glm_vec3_copy((vec3){ p.x, p.y, p.z }, result);
}

/** Transform a point into local coordinates in place.
 *
 * @param frame Frame of the caller
 * @param point Point transformed in place
 */
static void pcg_local_point(
    pcg_pose_t frame,
    vec3 point)
{
    pcg_pose_t p = pcg_local(frame, (pcg_pose_t){ point[0], point[1], point[2], 0 });
    glm_vec3_copy((vec3){ p.x, p.y, p.z }, point);
}

/** Track a shape read by a script query.
 *
 * @param ctx Script function context
 * @param e Entity to inspect
 */
static void pcg_read_shape(
    const ecs_function_ctx_t *ctx,
    ecs_entity_t e)
{
    if (e) {
        ecs_function_read(ctx, e, ecs_id(Position));
        ecs_function_read(ctx, e, ecs_id(Rotation));
        ecs_function_read(ctx, e, ecs_id(Shell));
        ecs_function_read(ctx, e, ecs_id(Path3D));
        ecs_function_read(ctx, e, ecs_id(PathPoints));
        const Shell *s = ecs_get(ctx->world, e, Shell);
        if (s && s->roof && ecs_is_alive(ctx->world, s->roof)) {
            ecs_function_read(ctx, s->roof, ecs_id(Roof));
        }
    }
}

/** Evaluate a spatial query in the coordinate frame of its caller.
 *
 * @param ctx Script function context
 * @param argc Number of script arguments
 * @param a Arguments of the script call
 * @param out Receives the script result
 */
static void pcg_query_fn(
    const ecs_function_ctx_t *ctx,
    int argc,
    const ecs_value_t *a,
    ecs_value_t *out)
{
    ecs_world_t *w = ctx->world;
    int op = (int)(intptr_t)ctx->ctx;
    int required = op == 7 ? 1 : op == 10 ? 2 : 3;
    ecs_entity_t owner = argc > required ? *(ecs_entity_t *)a[required].ptr : 0;
    pcg_pose_t frame = pcg_pose(w, owner), rotation = { .yaw = frame.yaw };
    vec3 position;
    if (op == 7) {
        pcg_world_point(frame, a[0].ptr, position);
        ecs_function_read(ctx, 0, ecs_id(TerrainWater));
        *(float *)out->ptr = box_pcg_water(w, position);
        goto done;
    }

    ecs_entity_t type = *(ecs_entity_t *)a[0].ptr;
    if (op == 10) {
        ecs_entity_t other = *(ecs_entity_t *)a[1].ptr;
        pcg_read_shape(ctx, type);
        pcg_read_shape(ctx, other);
        PcgSeam s = box_pcg_seam(w, type, other);
        if (s.found) {
            pcg_local_point(frame, s.position);
            s.low -= frame.y;
            s.high -= frame.y;
        }

        *(PcgSeam *)out->ptr = s;
        goto done;
    }

    pcg_world_point(frame, a[1].ptr, position);
    if (op == 8) {
        vec3 dir;
        pcg_world_point(rotation, a[2].ptr, dir);
        PcgHit h = box_pcg_raycast(w, type, position, dir);
        if (h.hit) {
            pcg_read_shape(ctx, h.entity);
            pcg_local_point(frame, h.position);
            pcg_local_point(rotation, h.normal);
        }

        *(PcgHit *)out->ptr = h;
    } else {
        PcgNear q = pcg_nearest(w, type, owner, position[0], position[2], *(float *)a[2].ptr);
        if (q.entity) {
            pcg_read_shape(ctx, q.entity);
            pcg_local_point(frame, q.position);
            pcg_local_point(rotation, q.normal);
            q.top -= frame.y;
            q.bottom -= frame.y;
        }

        *(PcgNear *)out->ptr = q;
    }
done:
    return;
}

bool pcg_dirty(
    const pcg_changes_t *s,
    ecs_entity_t e)
{
    return s->full || ecs_map_get(&s->active, e);
}

bool pcg_renewed(
    const pcg_changes_t *s,
    ecs_entity_t e,
    int flags)
{
    const ecs_map_val_t *value = ecs_map_get(&s->renewed, e);

    return value && (*value & flags);
}

void pcg_track_parents(
    const ecs_world_t *w,
    pcg_changes_t *s,
    ecs_entity_t e)
{
    while ((e = ecs_get_parent(w, e))) {
        if (ecs_map_get(&s->parents, e)) {
            break;
        }

        ecs_map_ensure(&s->parents, e);
    }
}

/** Invalidate a changed entity and all its descendants.
 *
 * @param w The world
 * @param s Model dependencies and changes
 * @param e Entity to inspect
 */
static void pcg_mark_tree(
    const ecs_world_t *w,
    pcg_changes_t *s,
    ecs_entity_t e)
{
    if (ecs_map_get(&s->active, e)) {
        goto done;
    }

    ecs_map_ensure(&s->active, e);
    ecs_map_remove(&s->socket_areas, e);
    if (!ecs_is_alive(w, e)) {
        goto done;
    }

    ecs_iter_t it = ecs_children(w, e);
    while (ecs_children_next(&it)) {
        for (int i = 0; i < it.count; i++) {
            pcg_mark_tree(w, s, it.entities[i]);
        }
    }
done:
    return;
}

/** Dispatch a script call to a procedural model operation.
 *
 * @param ctx Script function context
 * @param argc Number of script arguments
 * @param a Arguments of the script call
 * @param out Receives the script result
 */
static void pcg_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *a,
    ecs_value_t *out)
{
    ecs_world_t *w = ctx->world;
    if ((intptr_t)ctx->ctx >= 7) {
        pcg_query_fn(ctx, argc, a, out);
        goto done;
    }
#define ARG(T, i) (*(T*)a[i].ptr)
#define RETURN(T, ...) *(T*)out->ptr = __VA_ARGS__; break
    switch ((intptr_t)ctx->ctx) {
    case 0:
        RETURN(ecs_vec_t, box_pcg_rect(ARG(float, 0), ARG(float, 1)));
    case 1:
        RETURN(PcgEdge, box_pcg_edge(a[0].ptr, ARG(int32_t, 1)));
    case 2:
        RETURN(Position, box_pcg_along(ARG(PcgEdge, 0), ARG(float, 1), ARG(float, 2)));
    case 3:
        RETURN(PcgFrame,
            box_pcg_facade(a[0].ptr, ARG(bool, 1), ARG(int32_t, 2), ARG(float, 3), ARG(float, 4)));
    case 4:
        RETURN(int32_t, box_pcg_pick(ARG(int32_t, 0), ARG(int32_t, 1)));
    case 5:
        RETURN(float, box_pcg_rand(ARG(float, 0), ARG(float, 1)));
    case 6: {
        ecs_entity_t type = pcg_component(w, ARG(ecs_entity_t, 0), ecs_id(PcgSpan));
        if (type) {
            ecs_function_read(ctx, ARG(ecs_entity_t, 0), type);
        }

        ecs_function_read(ctx, ARG(ecs_entity_t, 0), ecs_id(Path3D));
        ecs_function_read(ctx, ARG(ecs_entity_t, 0), ecs_id(PathPoints));
        RETURN(PcgSection, box_pcg_section(w, ARG(ecs_entity_t, 0), ARG(float, 1)));
    }
    }
#undef ARG
#undef RETURN
done:
    return;
}

/** Sample the ground under a region.
 *
 * @param w The world
 * @param terrain Terrain entity
 * @param pose Position and heading
 * @param r Region to sample
 * @return Ground height
 */
static float pcg_region_ground(
    const ecs_world_t *w,
    ecs_entity_t terrain,
    pcg_pose_t pose,
    const PcgRegion *r)
{
    int faces = ecs_vec_count(&r->footprint), found = 0;
    float samples[16], perimeter = 0, along = 0;
    for (int i = 0; i < faces; i++) {
        perimeter += box_pcg_edge(&r->footprint, i).length;
    }

    int side = 0;
    PcgEdge edge = box_pcg_edge(&r->footprint, side);
    for (int i = 0; i < 16 && perimeter > 0; i++) {
        float u = (i + 0.5f) / 16;
        float station = u * perimeter;
        while (side + 1 < faces && station > along + edge.length) {
            along += edge.length;
            edge = box_pcg_edge(&r->footprint, ++side);
        }

        Position v = r->round
            ? (Position){ sinf(2 * GLM_PI * u) * r->width / 2, 0,
                          cosf(2 * GLM_PI * u) * r->depth / 2 }
            : box_pcg_along(edge, (station - along) / fmaxf(edge.length, 1e-6f), 0);
        pcg_pose_t p = pcg_transform(pose, (pcg_pose_t){ .x = v.x, .z = v.z });
        float h = 0;
        if (pcg_height(w, terrain, p.x, p.z, &h)) {
            int j = found++;
            while (j && samples[j - 1] > h) {
                samples[j] = samples[j - 1];
                j--;
            }

            samples[j] = h;
        }
    }

    float h = 0;
    if (found) {
        h = (samples[(found - 1) / 2] + samples[found / 2]) * 0.5f;
    } else {
        pcg_height(w, terrain, pose.x, pose.z, &h);
    }

    return h;
}

/** Derive interface values from the geometry of template instances.
 *
 * @param w The world
 * @param base Base component type
 * @param changes Model dependencies and changes
 */
static void pcg_derive(
    ecs_world_t *w,
    ecs_entity_t base,
    pcg_changes_t *changes)
{
    ecs_vec_t v = pcg_instances(w, base);
    for (int i = 0; i < ecs_vec_count(&v); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&v, ecs_entity_t, i);
        if (!pcg_dirty(changes, e) || !ecs_is_alive(w, e)) {
            continue;
        }

        if (changes->full) {
            pcg_track_parents(w, changes, e);
        }

        ecs_entity_t t = pcg_component(w, e, base);
        if (!t) {
            continue;
        }

        ecs_value_t dst = ecs_value_init(w, t, ecs_get_id(w, e, t));
        if (!dst.ptr) {
            continue;
        }

        bool changed;
        if (base == ecs_id(PcgSpan)) {
            const box_path_arc_t *arc = box_path_arc_get(w, e);
            PcgSpan s = *(PcgSpan *)dst.ptr;
            s.length = arc ? arc->total : 0;
            s.max_width = s.width;
            if (!s.seed) {
                s.seed = pcg_seed(w, e);
            }

            const PathPoints *pp = ecs_get(w, e, PathPoints);
            int count = pp ? ecs_vec_count(&pp->points) : 0;
            const PathPoint *points = count ? ecs_vec_first(&pp->points) : NULL;
            for (int j = 0; j < count; j++) {
                if (points[j].width > s.max_width || isnan(s.max_width)) {
                    s.max_width = points[j].width;
                }
            }

            changed = pcg_fill(w, dst, base, &s);
        } else {
            PcgRegion r = *(PcgRegion *)dst.ptr;
            if (!r.seed) {
                r.seed = pcg_seed(w, e);
            }

            if (ecs_vec_count(&r.footprint)) {
                pcg_dimensions(&r.footprint, &r.width, &r.depth);
            }

            pcg_pose_t p = pcg_pose(w, e);
            r.grade = -p.y;
            for (ecs_entity_t a = e; a; a = ecs_get_parent(w, a)) {
                if (ecs_has(w, a, Terrain)) {
                    PcgGroundSamples *samples = ecs_singleton_get_mut(w, PcgGroundSamples);
                    samples->owner = e;
                    r.grade += pcg_region_ground(w, a, p, &r);
                    samples->owner = 0;
                    break;
                }
            }

            changed = pcg_fill(w, dst, base, &r);
        }

        if (changed) {
            ecs_set_id(w, e, t, ecs_get_type_info(w, t)->size, dst.ptr);
        }

        ecs_value_fini(w, &dst);
    }

    ecs_vec_fini_t(NULL, &v, ecs_entity_t);
}

/** Invalidate producers whose sampled water levels changed.
 *
 * @param w The world
 * @param s Model dependencies and changes
 */
static void pcg_water_dependencies(
    ecs_world_t *w,
    pcg_changes_t *s)
{
    bool changed = s->water;
    s->water = false;
    ecs_iter_t it = ecs_each(w, TerrainWater);
    while (ecs_each_next(&it)) {
        const TerrainWater *v = ecs_field(&it, TerrainWater, 0);
        for (int i = 0; i < it.count; i++) {
            ecs_entity_t shape = v[i].shape;
            if (shape && ecs_is_alive(w, shape)) {
                ecs_map_ensure(&s->parents, shape);
                pcg_track_parents(w, s, shape);
            }

            changed |= pcg_dirty(s, it.entities[i]) || (shape && pcg_dirty(s, shape));
        }
    }

    if (s->full || !changed) {
        goto done;
    }

    box_pcg_eval_t ev = { .world = w };
    const pcg_ground_sample_t *samples = ecs_vec_first(&s->ground_samples);
    for (int i = 0; i < ecs_vec_count(&s->ground_samples); i++) {
        const pcg_ground_sample_t *p = samples + i;
        if (p->water && !pcg_dirty(s, p->owner) && !pcg_dirty(s, p->other) &&
            box_pcg_eval_water(&ev, (vec3){ p->x, p->y, p->z }, NULL) != p->height) {
            ecs_map_ensure(&s->active, p->owner);
        }
    }

    box_pcg_model_cache_fini(&ev);
done:
    return;
}

/** Apply pending input changes and resolve the procedural model.
 *
 * @param it System or observer iterator
 */
static void pcg_model_update(
    ecs_iter_t *it)
{
    ecs_world_t *w = it->world;
    pcg_changes_t *s = it->ctx;
    if (s->templates) {
        pcg_watch_templates(w, s);
    }

    if (s->targets) {
        pcg_watch_targets(w, s);
    }

    uint64_t ground = box_terrain_revision(w);
    if (!s->rebuild && ground != s->ground_revision) {
        const pcg_ground_sample_t *samples = ecs_vec_first(&s->ground_samples);
        for (int i = 0; i < ecs_vec_count(&s->ground_samples); i++) {
            const pcg_ground_sample_t *p = &samples[i];
            if (p->water) {
                continue;
            }

            float height = 0;
            bool found = ecs_is_alive(w, p->terrain) &&
                box_terrain_height(w, p->terrain, p->x, p->z, &height);
            if (found != p->found || height != p->height) {
                ecs_map_ensure(&s->pending, p->owner ? p->owner : p->terrain);
            }
        }
    }

    s->ground_revision = ground;

    uint64_t water = 0;
    if (ecs_count_id(w, ecs_id(TerrainWater))) {
        ecs_iter_t terrain = ecs_each(w, TerrainStatus);
        while (ecs_each_next(&terrain)) {
            for (int i = 0; i < terrain.count; i++) {
                int32_t updates, selects;
                box_terrain_counters(w, terrain.entities[i], &updates, &selects);
                water = box_pcg_hash(water, terrain.entities[i], updates);
            }
        }
    }

    bool stream = water != s->water_revision;
    s->water_revision = water;
    if (s->rebuild || ecs_map_count(&s->pending)) {
        s->full = s->rebuild;
        s->rebuild = false;
        ecs_map_clear(&s->active);
        ecs_map_clear(&s->renewed);
        if (s->full) {
            ecs_vec_clear(&s->ground_samples);
            ecs_map_clear(&s->socket_areas);
        } else {
            ecs_map_iter_t it = ecs_map_iter(&s->pending);
            while (ecs_map_next(&it)) {
                ecs_entity_t e = ecs_map_key(&it);
                if (!ecs_is_alive(w, e)) {
                    ecs_map_remove(&s->parents, e);
                } else if (ecs_map_get(&s->parents, e)) {
                    pcg_track_parents(w, s, e);
                }

                pcg_mark_tree(w, s, e);
            }
        }

        if (s->roofs && !s->full) {
            ecs_iter_t shells = ecs_each(w, Shell);
            while (ecs_each_next(&shells)) {
                const Shell *v = ecs_field(&shells, Shell, 0);
                for (int i = 0; i < shells.count; i++) {
                    if (v[i].roof && pcg_dirty(s, v[i].roof)) {
                        pcg_mark_tree(w, s, shells.entities[i]);
                    }
                }
            }
        }

        s->roofs = false;
        pcg_water_dependencies(w, s);
        ecs_map_clear(&s->pending);
        int retained = ecs_vec_count(&s->ground_samples);
        ecs_singleton_get_mut(w, PcgGroundSamples)->collect = &s->ground_samples;
        pcg_derive(w, ecs_id(PcgRegion), s);
        pcg_derive(w, ecs_id(PcgSpan), s);
        pcg_resolve(w, s);
        ecs_singleton_get_mut(w, PcgGroundSamples)->collect = NULL;
        pcg_ground_sample_t *samples = ecs_vec_first(&s->ground_samples);
        int keep = 0;
        for (int i = 0; i < ecs_vec_count(&s->ground_samples); i++) {
            const pcg_ground_sample_t *p = samples + i;
            if (i >= retained || (p->owner && !pcg_dirty(s, p->owner) &&
                !(p->other && pcg_dirty(s, p->other)) &&
                !(p->producer && pcg_renewed(s, p->owner, p->producer)) &&
                !(p->other && p->producer && pcg_renewed(s, p->other, p->producer)))) {
                samples[keep++] = *p;
            }
        }

        ecs_vec_set_count_t(NULL, &s->ground_samples, pcg_ground_sample_t, keep);
    } else if (stream) {
        pcg_water_update(w);
    }
}

void box_pcg_model_import(
    ecs_world_t *w)
{
    ECS_COMPONENT_DEFINE(w, PcgGroundSamples);
    ecs_singleton_set(w, PcgGroundSamples, { 0 });
    ECS_COMPONENT_DEFINE(w, PcgOutput);
    ecs_add_id(w, ecs_id(PcgOutput), EcsDontFragment);
    ECS_COMPONENT_DEFINE(w, PcgOccupied);
    ECS_TAG_DEFINE(w, PcgHidden);
    ECS_COMPONENT_DEFINE(w, PcgPlumbState);
    ECS_COMPONENT_DEFINE(w, PcgWaterMesh);
    ecs_entity_t module = ecs_lookup_child(w, ecs_get_scope(w), "pcg");
    ecs_entity_t f = ecs_id(ecs_f32_t), i = ecs_id(ecs_i32_t), e = ecs_id(ecs_entity_t);
    ecs_entity_t v = ecs_id(vec3), fp = flecs_script_vector_type(w, ecs_id(PlanPoint));
#define FN(id, n, r, ...) ecs_function(w,{.name=n,.parent=module,.return_type=r, \
    .params={__VA_ARGS__},.callback=pcg_fn,.ctx=(void*)(intptr_t)id,.reactive=id>=6})
    FN(0, "rect", fp, { "width", f }, { "depth", f });
    FN(1, "edge", ecs_id(PcgEdge), { "footprint", fp }, { "side", i });
    FN(2, "along", ecs_id(Position), { "edge", ecs_id(PcgEdge) }, { "t", f }, { "y", f });
    FN(3, "facade", ecs_id(PcgFrame), { "footprint", fp }, { "round", ecs_id(ecs_bool_t) },
        { "side", i }, { "u", f }, { "y", f });
    FN(4, "pick", i, { "seed", i }, { "count", i });
    FN(5, "rand", f, { "i", f }, { "j", f });
    FN(6, "section", ecs_id(PcgSection), { "span", e }, { "station", f });
    FN(7, "water", f, { "position", v }, { "frame", e, true });
    FN(8, "raycast", ecs_id(PcgHit), { "type", e }, { "from", v }, { "dir", v },
        { "frame", e, true });
    FN(9, "nearest", ecs_id(PcgNear), { "type", e }, { "position", v }, { "radius", f },
        { "frame", e, true });
    FN(10, "seam", ecs_id(PcgSeam), { "a", e }, { "b", e }, { "frame", e, true });
#undef FN
    ecs_system(w, { .entity = ecs_entity(w, { .name = "PcgModelUpdate" }),
                      .phase = EcsOnUpdate,
                      .callback = pcg_model_update,
                      .immediate = true,
                      .ctx = pcg_changes_init(w),
                      .ctx_free = pcg_changes_free });
}
