/**
 * @file pcg/interfaces.c
 * @brief Read and populate template interfaces and sample path sections.
 */

#include "model.h"
#include <math.h>
#include <float.h>
#include <string.h>

ecs_vec_t box_pcg_rect(
    float width,
    float depth)
{
    float x = width / 2, z = depth / 2;
    PlanPoint points[] = { { -x, z }, { x, z }, { x, -z }, { -x, -z } };
    ecs_vec_t result;
    ecs_vec_init_t(NULL, &result, PlanPoint, 4);
    ecs_vec_set_count_t(NULL, &result, PlanPoint, 4);
    ecs_os_memcpy(ecs_vec_first(&result), points, sizeof(points));

    return result;
}

PcgEdge box_pcg_edge(
    const ecs_vec_t *fp,
    int32_t side)
{
    PcgEdge result;
    int n = ecs_vec_count(fp);
    if (n < 2) {
        result = (PcgEdge){ 0 };
        goto done;
    }

    const PlanPoint *p = ecs_vec_first(fp);
    side = (side % n + n) % n;
    PlanPoint a = p[side], b = p[(side + 1) % n];
    float dx = b.x - a.x, dz = b.z - a.z, l = hypotf(dx, dz);
    float s = l > 0 ? 1 / l : 0;
    result = (
        PcgEdge){ { a.x, 0, a.z }, { b.x, 0, b.z }, l, atan2f(-dz, dx), { -dz * s, 0, dx * s } };
done:
    return result;
}

Position box_pcg_along(
    PcgEdge e,
    float t,
    float y)
{
    return (Position){ e.start[0] + t * (e.end[0] - e.start[0]), y,
        e.start[2] + t * (e.end[2] - e.start[2]) };
}

void pcg_dimensions(
    const ecs_vec_t *fp,
    float *width,
    float *depth)
{
    const PlanPoint *p = ecs_vec_first(fp);
    float x = FLT_MAX, z = FLT_MAX, X = -FLT_MAX, Z = -FLT_MAX;
    for (int i = 0; i < ecs_vec_count(fp); i++) {
        x = fminf(x, p[i].x);
        X = fmaxf(X, p[i].x);
        z = fminf(z, p[i].z);
        Z = fmaxf(Z, p[i].z);
    }

    *width = fmaxf(0, X - x);
    *depth = fmaxf(0, Z - z);
}

PcgFrame box_pcg_facade(
    const ecs_vec_t *fp,
    bool round,
    int32_t side,
    float u,
    float y)
{
    PcgFrame result;
    if (round) {
        float w, d;
        pcg_dimensions(fp, &w, &d);
        float a = 2 * GLM_PI * u, s = sinf(a), c = cosf(a);
        float yaw = atan2f(s * d, c * w);
        result = (PcgFrame){ { w * s / 2, y, d * c / 2 }, yaw, { sinf(yaw), 0, cosf(yaw) },
            GLM_PI * (w + d) / 2 };
        goto done;
    }

    PcgEdge e = box_pcg_edge(fp, side);
    Position p = box_pcg_along(e, u, y);
    result = (PcgFrame){ { p.x, y, p.z }, e.yaw, { e.normal[0], 0, e.normal[2] }, e.length };
done:
    return result;
}

float box_pcg_rand(
    float i,
    float j)
{
    double x = sin(i * 12.9898 + j * 78.233) * 43758.5453;

    return (float)(x - floor(x));
}

int32_t box_pcg_pick(
    int32_t seed,
    int32_t count)
{
    return count > 0 ? (int32_t)(box_pcg_hash(seed, 0, 0) % (uint32_t)count) : 0;
}

bool box_pcg_derived(
    const ecs_world_t *w,
    ecs_entity_t t,
    ecs_entity_t base)
{
    bool result = true;
    while (t && ecs_is_alive(w, t)) {
        if (t == base) {
            goto done;
        }

        t = ecs_get_target(w, t, EcsIsA, 0);
    }

    result = false;
done:
    return result;
}

ecs_entity_t pcg_component(
    const ecs_world_t *w,
    ecs_entity_t e,
    ecs_entity_t base)
{
    ecs_entity_t result = 0;
    if (!base || !e || !ecs_is_alive(w, e)) {
        goto done;
    }

    const ecs_type_t *t = ecs_get_type(w, e);
    for (int i = 0; t && i < t->count; i++) {
        ecs_id_t id = t->array[i];
        if (!(id & ECS_ID_FLAGS_MASK) && box_pcg_derived(w, id, base)) {
            result = id;
            goto done;
        }
    }

    result = 0;
done:
    return result;
}

const ecs_member_t *pcg_member(
    const ecs_world_t *w,
    ecs_entity_t type,
    const char *name)
{
    const ecs_member_t *result;
    const EcsStruct *st = type ? ecs_get(w, type, EcsStruct) : NULL;
    if (st) {
        const ecs_member_t *m = ecs_vec_first(&st->members);
        for (int i = 0; i < ecs_vec_count(&st->members); i++) {
            if (!strcmp(m[i].name, name)) {
                result = m + i;
                goto done;
            }
        }
    }

    result = NULL;
done:
    return result;
}

float pcg_float(
    const ecs_world_t *w,
    ecs_entity_t e,
    ecs_entity_t t,
    const char *name)
{
    const ecs_member_t *m = pcg_member(w, t, name);
    const char *v = m && m->type == ecs_id(ecs_f32_t) ? ecs_get_id(w, e, t) : NULL;

    return v ? *(const float *)(v + m->offset) : 0;
}

bool pcg_fill(
    const ecs_world_t *w,
    ecs_value_t dst,
    ecs_entity_t type,
    const void *ptr)
{
    bool result = false;
    if (!type || !ptr || !box_pcg_derived(w, dst.type, type)) {
        goto done;
    }

    const EcsStruct *st = ecs_get(w, type, EcsStruct);
    const ecs_member_t *m = ecs_vec_first(&st->members);
    bool changed = false;
    for (int i = 0; i < ecs_vec_count(&st->members); i++) {
        const ecs_member_t *to = pcg_member(w, dst.type, m[i].name);
        if (!to || to->type != m[i].type) {
            continue;
        }

        void *d = (char *)dst.ptr + to->offset;
        const void *s = (const char *)ptr + m[i].offset;
        if (!strcmp(m[i].name, "footprint")) {
            const ecs_vec_t *fp = s;
            if (!ecs_vec_count(fp)) {
                continue;
            }

            if (ecs_vec_count(fp) == ecs_vec_count((ecs_vec_t *)d) &&
                !memcmp(ecs_vec_first(fp), ecs_vec_first((ecs_vec_t *)d),
                    ecs_vec_count(fp) * sizeof(PlanPoint))) {
                continue;
            }

            ecs_vec_fini_t(NULL, (ecs_vec_t *)d, PlanPoint);
            *(ecs_vec_t *)d = ecs_vec_copy_t(NULL, fp, PlanPoint);
        } else {
            size_t size = ecs_get_type_info(w, to->type)->size;
            if (!memcmp(d, s, size)) {
                continue;
            }

            memcpy(d, s, size);
        }

        changed = true;
    }

    result = changed;
done:
    return result;
}

void box_pcg_instantiate(
    ecs_world_t *w,
    ecs_entity_t e,
    ecs_entity_t type,
    ecs_value_t value,
    ecs_entity_t interface,
    const void *args)
{
    if (!type || !ecs_is_alive(w, type)) {
        goto done;
    }

    if (ecs_has_id(w, type, EcsPrefab)) {
        if (!ecs_has_pair(w, e, EcsIsA, type)) {
            ecs_add_pair(w, e, EcsIsA, type);
        }

        goto done;
    }

    const ecs_type_info_t *ti = ecs_get_type_info(w, type);
    if (!ti) {
        ecs_add_id(w, e, type);
        goto done;
    }

    ecs_value_t v = value.type == type && value.ptr ? ecs_value_init(w, type, value.ptr)
                                                    : ecs_value_new(w, type);
    pcg_fill(w, v, interface, args);
    const void *old = ecs_get_id(w, e, type);
    if (!old ||
        (ti->hooks.equals ? !ti->hooks.equals(old, v.ptr, ti) : memcmp(old, v.ptr, ti->size))) {
        ecs_set_id(w, e, type, ti->size, v.ptr);
    }

    ecs_value_fini(w, &v);
done:
    return;
}

bool pcg_linear_segment(
    const vec3 *c)
{
    bool result = false;
    for (int i = 0; i < 3; i++) {
        float d = c[3][i] - c[0][i];
        float step = d / 3;
        if ((c[1][i] != c[0][i] + step && c[1][i] != c[0][i] + d * (1.0f / 3)) ||
            (c[2][i] != c[3][i] - step && c[2][i] != c[0][i] + d * (2.0f / 3))) {
            goto done;
        }
    }

    result = true;
done:
    return result;
}

pcg_sections_t pcg_sections(
    const ecs_world_t *w,
    ecs_entity_t e,
    const box_path_arc_t *arc,
    ecs_entity_t type)
{
    const PathPoints *pp = ecs_get(w, e, PathPoints);

    return (pcg_sections_t){
        .arc = arc,
        .points = pp ? ecs_vec_first(&pp->points) : NULL,
        .count = pp ? ecs_vec_count(&pp->points) : 0,
        .width = pcg_float(w, e, type, "width"),
        .height = pcg_float(w, e, type, "height")
    };
}

PcgSection pcg_section_at(
    const pcg_sections_t *sections,
    float station)
{
    const box_path_arc_t *arc = sections->arc;
    PcgSection r = { .width = sections->width, .height = sections->height };
    vec3 t;
    box_path_arc_eval(arc, station, r.position, t);
    r.yaw = atan2f(-t[2], t[0]);
    if (sections->count) {
        int i = 0, hi = arc->count, n = sections->count;
        while (i + 1 < hi) {
            int mid = (i + hi) / 2;
            if (station > arc->anchors[mid]) {
                i = mid;
            } else {
                hi = mid;
            }
        }

        float f = glm_clamp(
            (station - arc->anchors[i]) / fmaxf(0.00001f, arc->anchors[i + 1] - arc->anchors[i]), 0,
            1);
        const PathPoint *p = sections->points;
        PathPoint a = i < n ? p[i] : (PathPoint){ 0 };
        PathPoint b = i + 1 < n ? p[i + 1] : arc->closed ? p[0] : (PathPoint){ 0 };
        r.width = glm_lerp(a.width ? a.width : r.width, b.width ? b.width : r.width, f);
        r.height = glm_lerp(a.height ? a.height : r.height, b.height ? b.height : r.height, f);
    }

    return r;
}

PcgSection box_pcg_section(
    ecs_world_t *w,
    ecs_entity_t e,
    float station)
{
    PcgSection result;
    const box_path_arc_t *arc = e && ecs_is_alive(w, e) ? box_path_arc_get(w, e) : NULL;
    if (!arc || !arc->valid || !arc->count) {
        result = (PcgSection){0};
        goto done;
    }

    pcg_sections_t sections = pcg_sections(w, e, arc, pcg_component(w, e, ecs_id(PcgSpan)));
    result = pcg_section_at(&sections, station);
done:
    return result;
}
