#include "../geometry/mesh_cache.h"
#include "../spatial/spatial.h"

typedef struct pcg_pose_t {
    float x, y, z, yaw;
} pcg_pose_t;

typedef struct pcg_line_t {
    float x, z, dx, dz, length, station;
    int side;
    float arc_length, width, width_delta;
} pcg_line_t;

typedef struct pcg_shape_t {
    ecs_entity_t e, type;
    pcg_pose_t pose;
    ecs_vec_t lines;
    float width, height, minx, minz, maxx, maxz;
    float overhang, radius;
    bool closed, path, loop, geometry;
    uint64_t geometry_hash, revision;
    const TerrainWater *water;
} pcg_shape_t;

static pcg_pose_t pcg_transform(pcg_pose_t p, pcg_pose_t q)
{
    float c = cosf(p.yaw), s = sinf(p.yaw);
    return (
        pcg_pose_t){ p.x + c * q.x + s * q.z, p.y + q.y, p.z - s * q.x + c * q.z, p.yaw + q.yaw };
}

static pcg_pose_t pcg_local(pcg_pose_t p, pcg_pose_t q)
{
    return pcg_transform(
        (pcg_pose_t){ .yaw = -p.yaw }, (pcg_pose_t){ q.x - p.x, q.y - p.y, q.z - p.z, q.yaw });
}

static pcg_pose_t pcg_world_pose(const ecs_world_t *w, ecs_entity_t e, pcg_pose_t p)
{
    for (; e; e = ecs_get_parent(w, e)) {
        const Position *x = ecs_get(w, e, Position);
        const Rotation *r = ecs_get(w, e, Rotation);
        pcg_pose_t q = { x ? x->x : 0, x ? x->y : 0, x ? x->z : 0, r ? r->y : 0 };
        p = pcg_transform(q, p);
    }
    return p;
}

static pcg_pose_t pcg_pose(const ecs_world_t *w, ecs_entity_t e)
{
    return pcg_world_pose(w, e, (pcg_pose_t){ 0 });
}

typedef struct PcgOccupied {
    pcg_pose_t pose;
    float width, height, depth;
} PcgOccupied;

static ECS_COMPONENT_DECLARE(PcgOccupied);

static bool pcg_under(const ecs_world_t *w, ecs_entity_t e, ecs_entity_t root)
{
    for (; e; e = ecs_get_parent(w, e)) {
        if (e == root) {
            return true;
        }
    }
    return false;
}

static void pcg_line(pcg_shape_t *shape, pcg_pose_t a, pcg_pose_t b, float station, int side)
{
    float dx = b.x - a.x, dz = b.z - a.z, l = hypotf(dx, dz);
    if (l < 1e-6f) {
        return;
    }
    *ecs_vec_append_t(NULL, &shape->lines, pcg_line_t) =
        (pcg_line_t){ a.x, a.z, dx, dz, l, station, side };
    shape->minx = fminf(shape->minx, fminf(a.x, b.x));
    shape->minz = fminf(shape->minz, fminf(a.z, b.z));
    shape->maxx = fmaxf(shape->maxx, fmaxf(a.x, b.x));
    shape->maxz = fmaxf(shape->maxz, fmaxf(a.z, b.z));
}

typedef struct pcg_ground_sample_t {
    ecs_entity_t terrain, owner, other;
    float x, z, height;
    bool found;
    int producer;
    float y;
    bool water;
} pcg_ground_sample_t;

typedef struct PcgGroundSamples {
    ecs_vec_t *collect;
    ecs_entity_t owner, other;
    int producer;
} PcgGroundSamples;

static ECS_COMPONENT_DECLARE(PcgGroundSamples);

static bool pcg_height(const ecs_world_t *w, ecs_entity_t terrain, float x, float z, float *height)
{
    bool found = box_terrain_height(w, terrain, x, z, height);
    const PcgGroundSamples *samples = ecs_singleton_get(w, PcgGroundSamples);
    if (samples && samples->collect) {
        *ecs_vec_append_t(NULL, samples->collect, pcg_ground_sample_t) =
            (pcg_ground_sample_t){ terrain, samples->owner, samples->other, x, z, *height, found,
                samples->producer, 0, false };
    }
    return found;
}

static ecs_entity_t pcg_ground_of(const ecs_world_t *w, ecs_entity_t e)
{
    while (e && !ecs_has(w, e, Terrain)) {
        e = ecs_get_parent(w, e);
    }
    return e;
}

static float pcg_surface_at(const ecs_world_t *w, ecs_entity_t terrain, pcg_pose_t p)
{
    float h = 0;
    if (terrain) {
        pcg_height(w, terrain, p.x, p.z, &h);
    }
    return h;
}

static float pcg_surface(const ecs_world_t *w, ecs_entity_t e, pcg_pose_t p)
{
    return pcg_surface_at(w, pcg_ground_of(w, e), p);
}

static void pcg_geometry_bounds(
    const ecs_world_t *w, const box_mesh_cache_t *cache, ecs_entity_t e, WorldBounds *out)
{
    if (ecs_has_id(w, e, EcsPrefab) || ecs_has_id(w, e, SpatialIgnore) ||
        ecs_has_id(w, e, EcsDisabled)) {
        return;
    }
    vec3 min, max;
    bool ui;
    if (ecs_has(w, e, ShapeMesh) && box_spatial_local(w, cache, e, min, max, &ui, NULL)) {
        WorldTransform buf;
        const WorldTransform *t = box_transform_world(w, e, &buf);
        vec3 lo, hi;
        if (t) {
            box_transform_bounds(t, min, max, lo, hi);
        } else {
            glm_vec3_copy(min, lo);
            glm_vec3_copy(max, hi);
        }
        if (!out->valid) {
            glm_vec3_copy(lo, out->min);
            glm_vec3_copy(hi, out->max);
            out->valid = true;
        } else {
            glm_vec3_minv(out->min, lo, out->min);
            glm_vec3_maxv(out->max, hi, out->max);
        }
    }
    ecs_iter_t it = ecs_children(w, e);
    while (ecs_children_next(&it)) {
        for (int i = 0; i < it.count; i++) {
            pcg_geometry_bounds(w, cache, it.entities[i], out);
        }
    }
}

static uint64_t pcg_mesh_bounds(const ecs_world_t *w, ecs_entity_t e, WorldBounds *bounds)
{
    pcg_geometry_bounds(w, box_mesh_cache_of(w), e, bounds);
    uint64_t h = box_hash_bytes(BOX_HASH_SEED, bounds->min, sizeof(bounds->min));
    return box_hash_bytes(h, bounds->max, sizeof(bounds->max)) ^ bounds->valid;
}

static pcg_shape_t pcg_shape(const ecs_world_t *w, ecs_entity_t e, ecs_entity_t t)
{
    pcg_pose_t p = pcg_pose(w, e);
    pcg_shape_t r = { .e = e,
        .pose = p,
        .type = t,
        .height = pcg_float(w, e, t, "height"),
        .minx = FLT_MAX,
        .minz = FLT_MAX,
        .maxx = -FLT_MAX,
        .maxz = -FLT_MAX };
    ecs_vec_init_t(NULL, &r.lines, pcg_line_t, 0);
    const Shell *shell = ecs_get(w, e, Shell);
    const Ellipse *oval = ecs_get(w, e, Ellipse);
    const Box *box = ecs_get(w, e, Box);
    const Rectangle *rect = ecs_get(w, e, Rectangle);
    const box_path_arc_t *arc = ecs_has(w, e, Path3D) ? box_path_arc_get(w, e) : NULL;
    if (arc && arc->valid) {
        r.path = true;
        r.loop = arc->closed;
        r.width = pcg_float(w, e, t, "width");
        const TerrainWater *water = ecs_get(w, e, TerrainWater);
        if (!r.width && water) {
            r.width = water->width;
        }
        pcg_pose_t prev = { 0 };
        const PathPoints *pp = ecs_get(w, e, PathPoints);
        const PathPoint *points = pp ? ecs_vec_first(&pp->points) : NULL;
        int sections = pp ? ecs_vec_count(&pp->points) : 0;
        ecs_vec_set_size_t(NULL, &r.lines, pcg_line_t, arc->count);
        for (int i = 0; i <= arc->count; i++) {
            float length = i ? arc->anchors[i] - arc->anchors[i - 1] : 0;
            int n = (int)fminf(24, ceilf(length * 3));
            if (!i || (n > 1 && pcg_linear_segment(arc->cubics[i - 1]))) {
                n = 1;
            }
            float step = n ? length / n : 0;
            int next = arc->closed && i == arc->count ? 0 : i;
            float start = i && i - 1 < sections ? points[i - 1].width : 0;
            float end = next < sections ? points[next].width : 0;
            start = start > 0 ? start : r.width;
            end = end > 0 ? end : r.width;
            for (int j = 0; j < n; j++) {
                float d = arc->anchors[i] - (n - 1 - j) * step;
                vec3 x;
                if (j == n - 1) {
                    glm_vec3_copy(i ? arc->cubics[i - 1][3] : arc->cubics[0][0], x);
                } else {
                    box_path_arc_eval(arc, d, x, NULL);
                }
                pcg_pose_t q = pcg_transform(p, (pcg_pose_t){ x[0], x[1], x[2], 0 });
                if (i) {
                    int before = ecs_vec_count(&r.lines);
                    pcg_line(&r, prev, q, d - step, i - 1);
                    if (ecs_vec_count(&r.lines) != before) {
                        pcg_line_t *line = ecs_vec_last_t(&r.lines, pcg_line_t);
                        line->arc_length = step;
                        line->width_delta = (end - start) / n;
                        line->width = start + j * line->width_delta;
                    }
                }
                prev = q;
            }
        }
    } else {
        const PcgRegion *region =
            box_pcg_derived(w, t, ecs_id(PcgRegion)) ? ecs_get_id(w, e, t) : NULL;
        const ecs_vec_t *fp = region ? &region->footprint : shell ? &shell->footprint : NULL;
        float x = oval ? oval->radius[0] : box ? box->x / 2 : rect ? rect->size[0] / 2 : 0;
        float z = oval ? oval->radius[1] : box ? box->z / 2 : rect ? rect->size[1] / 2 : 0;
        if (shell) {
            r.height = shell->height;
            r.width = shell->thickness;
        } else if (box) {
            r.height = box->y;
            r.pose.y -= box->y / 2;
        }
        if (!fp && !box && !rect && !oval && ecs_id(ShapeMesh)) {
            r.geometry = true;
            WorldBounds bounds = { 0 };
            r.geometry_hash = pcg_mesh_bounds(w, e, &bounds);
            if (bounds.valid) {
                x = (bounds.max[0] - bounds.min[0]) / 2;
                z = (bounds.max[2] - bounds.min[2]) / 2;
                p = (pcg_pose_t){ bounds.min[0] + x, bounds.min[1], bounds.min[2] + z, 0 };
                r.pose.y = p.y;
                r.height = bounds.max[1] - bounds.min[1];
            }
        }
        bool round = oval || (region && region->round) || (shell && shell->round);
        if (round && fp) {
            pcg_dimensions(fp, &x, &z);
            x /= 2;
            z /= 2;
        }
        int n = round ? 32 : fp ? ecs_vec_count(fp) : x && z ? 4 : 0;
        r.closed = n >= 3;
        pcg_pose_t prev = { 0 };
        for (int i = 0; i <= n && n; i++) {
            float a = i * 2 * GLM_PI / n;
            PlanPoint v =
                round ? (PlanPoint){ x * sinf(a), z * cosf(a) }
                : fp  ? *ecs_vec_get_t(fp, PlanPoint, i % n)
                      : (PlanPoint){ i % 4 == 1 || i % 4 == 2 ? x : -x, i % 4 < 2 ? z : -z };
            pcg_pose_t q = pcg_transform(p, (pcg_pose_t){ .x = v.x, .z = v.z });
            if (i) {
                pcg_line(&r, prev, q, 0, i - 1);
            }
            prev = q;
        }
    }
    return r;
}

static float pcg_project(const pcg_line_t *l, float x, float z)
{
    return glm_clamp(((x - l->x) * l->dx + (z - l->z) * l->dz) / (l->length * l->length), 0, 1);
}

static float pcg_water_width(const TerrainWater *t, float base, float sample)
{
    float size = t->width ? t->width : base;
    if (sample > 0 && t->section != SectionUniform) {
        size = sample + (t->section == SectionOffset ? size - base : 0);
    }
    return size;
}

static PcgNear pcg_near_shape(const ecs_world_t *w, const pcg_shape_t *s, float x, float z)
{
    PcgNear r = {
        .entity = s->e, .distance = FLT_MAX, .top = s->pose.y + s->height, .bottom = s->pose.y
    };
    bool inside = false;
    const pcg_line_t *lines = ecs_vec_first(&s->lines);
    float station = 0;
    for (int i = 0; i < ecs_vec_count(&s->lines); i++) {
        const pcg_line_t l = lines[i];
        if ((l.z > z) != (l.z + l.dz > z) && x < l.x + (z - l.z) * l.dx / l.dz) {
            inside = !inside;
        }
        float t = pcg_project(&l, x, z), px = l.x + t * l.dx, pz = l.z + t * l.dz;
        float d = (px - x) * (px - x) + (pz - z) * (pz - z);
        if (d < r.distance) {
            station = l.station + t * l.arc_length;
            r.distance = d;
            r.position[0] = px;
            r.position[2] = pz;
            r.normal[0] = -l.dz / l.length;
            r.normal[2] = l.dx / l.length;
        }
    }
    if (!lines) {
        r.position[0] = s->pose.x;
        r.position[2] = s->pose.z;
        r.distance = hypotf(x - s->pose.x, z - s->pose.z);
    } else {
        r.distance = sqrtf(r.distance);
    }
    if (s->path) {
        PcgSection sec = box_pcg_section((ecs_world_t *)w, s->e, station);
        float half = (s->water       ? pcg_water_width(s->water, s->width, sec.width)
                         : sec.width ? sec.width
                                     : s->width) /
                     2;
        if ((x - r.position[0]) * r.normal[0] + (z - r.position[2]) * r.normal[2] < 0) {
            glm_vec3_negate(r.normal);
        }
        glm_vec3_muladds(r.normal, half, r.position);
        r.distance -= half;
        r.bottom += sec.position[1];
        r.top = r.bottom + sec.height;
    } else if (s->closed && inside) {
        r.distance = -r.distance;
    }
    r.position[1] = r.bottom;
    return r;
}

static bool pcg_intersect(pcg_line_t a, pcg_line_t b, float *t, float *u)
{
    double det = (double)a.dx * b.dz - (double)a.dz * b.dx;
    if (fabs(det) < 1e-7) {
        return false;
    }
    double x = (double)b.x - a.x, z = (double)b.z - a.z;
    *t = (float)((x * b.dz - z * b.dx) / det);
    *u = (float)((x * a.dz - z * a.dx) / det);
    return *t >= 0 && *u >= 0 && *t <= 1 && *u <= 1;
}

static ecs_vec_t pcg_entities(const ecs_world_t *w, ecs_entity_t id)
{
    ecs_vec_t v;
    ecs_vec_init_t(NULL, &v, ecs_entity_t, 0);
    ecs_iter_t it = ecs_each_id(w, id);
    while (ecs_each_next(&it)) {
        if (ecs_table_has_id(w, it.table, EcsPrefab) ||
            ecs_table_has_id(w, it.table, EcsDisabled)) {
            continue;
        }
        for (int i = 0; i < it.count; i++) {
            *ecs_vec_append_t(NULL, &v, ecs_entity_t) = it.entities[i];
        }
    }
    return v;
}

static ecs_vec_t pcg_instances(const ecs_world_t *w, ecs_entity_t type)
{
    ecs_vec_t v = pcg_entities(w, type);
    ecs_vec_t children = pcg_entities(w, ecs_pair(EcsIsA, type));
    for (int i = 0; i < ecs_vec_count(&children); i++) {
        ecs_entity_t child = *ecs_vec_get_t(&children, ecs_entity_t, i);
        if (ecs_has(w, child, EcsComponent)) {
            ecs_vec_t sub = pcg_instances(w, child);
            for (int j = 0; j < ecs_vec_count(&sub); j++) {
                *ecs_vec_append_t(NULL, &v, ecs_entity_t) = *ecs_vec_get_t(&sub, ecs_entity_t, j);
            }
            ecs_vec_fini_t(NULL, &sub, ecs_entity_t);
        }
    }
    ecs_vec_fini_t(NULL, &children, ecs_entity_t);
    return v;
}

static void pcg_watch_input(const ecs_world_t *w, box_terrain_watch_t *watch, ecs_entity_t e)
{
    if (e && ecs_is_alive(w, e)) {
        box_terrain_watch_add(w, watch, e);
        watch->dynamic |= box_transform_dynamic(w, ecs_get_table(w, e));
    }
}

static bool pcg_kind_matches(const box_pcg_kind_t *kind, const ecs_vec_t *entities)
{
    if (!kind->measured || ecs_vec_count(entities) != ecs_vec_count(&kind->instances)) {
        return false;
    }
    const pcg_shape_t *shapes = ecs_vec_first(&kind->instances);
    const ecs_entity_t *ids = ecs_vec_first(entities);
    for (int i = 0; i < ecs_vec_count(entities); i++) {
        if (shapes[i].e != ids[i]) {
            return false;
        }
    }
    return true;
}

static const pcg_shape_t *pcg_cached_shapes(
    const ecs_world_t *w, ecs_entity_t type, const ecs_vec_t *entities)
{
    const box_pcg_world_t *pw = box_pcg_world_get(w);
    if (!pw || !pw->active || pw->refresh || pw->inputs.dynamic ||
        pw->inputs.seen != pw->inputs.revision) {
        return NULL;
    }
    for (int i = 0; i < pw->kind_count; i++) {
        const box_pcg_kind_t *kind = &pw->kinds[i];
        if (kind->model && kind->entity == type && pcg_kind_matches(kind, entities)) {
            return ecs_vec_first(&kind->instances);
        }
    }
    return NULL;
}

static PcgNear pcg_nearest(
    const ecs_world_t *w, ecs_entity_t type, ecs_entity_t skip, float x, float z, float radius)
{
    PcgNear r = { .distance = radius };
    ecs_vec_t entities = pcg_instances(w, type);
    const pcg_shape_t *cached = pcg_cached_shapes(w, type, &entities);
    for (int i = 0; i < ecs_vec_count(&entities); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&entities, ecs_entity_t, i);
        if (skip && (pcg_under(w, skip, e) || pcg_under(w, e, skip))) {
            continue;
        }
        PcgNear q;
        if (cached) {
            q = pcg_near_shape(w, cached + i, x, z);
        } else {
            pcg_shape_t s = pcg_shape(w, e, pcg_component(w, e, type));
            q = pcg_near_shape(w, &s, x, z);
            ecs_vec_fini_t(NULL, &s.lines, pcg_line_t);
        }
        if (q.distance <= r.distance) {
            r = q;
        }
    }
    ecs_vec_fini_t(NULL, &entities, ecs_entity_t);
    return r;
}

PcgNear box_pcg_nearest(ecs_world_t *w, ecs_entity_t type, vec3 position, float radius)
{
    return pcg_nearest(w, type, 0, position[0], position[2], radius);
}

float box_pcg_distance(const ecs_world_t *w, ecs_entity_t type, ecs_entity_t skip, float x, float z)
{
    return pcg_nearest(w, type, skip, x, z, FLT_MAX).distance;
}

typedef struct pcg_water_body_t {
    pcg_shape_t shape;
    ecs_entity_t terrain;
    float level, margin;
} pcg_water_body_t;

typedef struct pcg_clip_t {
    ecs_entity_t entity;
    box_pcg_shape_t shape;
} pcg_clip_t;

typedef struct pcg_model_cache_t {
    ecs_vec_t water, clips;
    bool water_ready;
} pcg_model_cache_t;

static pcg_model_cache_t *pcg_model_cache(box_pcg_eval_t *ev)
{
    if (!ev->model) {
        ev->model = ecs_os_calloc_t(pcg_model_cache_t);
        ecs_vec_init_t(NULL, &ev->model->water, pcg_water_body_t, 0);
        ecs_vec_init_t(NULL, &ev->model->clips, pcg_clip_t, 0);
    }
    return ev->model;
}

void box_pcg_model_cache_fini(box_pcg_eval_t *ev)
{
    pcg_model_cache_t *cache = ev->model;
    if (!cache) {
        return;
    }
    for (int i = 0; i < ecs_vec_count(&cache->clips); i++) {
        box_pcg_shape_fini(&ecs_vec_get_t(&cache->clips, pcg_clip_t, i)->shape);
    }
    for (int i = 0; i < ecs_vec_count(&cache->water); i++) {
        ecs_vec_fini_t(NULL, &ecs_vec_get_t(&cache->water, pcg_water_body_t, i)->shape.lines,
            pcg_line_t);
    }
    ecs_vec_fini_t(NULL, &cache->water, pcg_water_body_t);
    ecs_vec_fini_t(NULL, &cache->clips, pcg_clip_t);
    ecs_os_free(cache);
    ev->model = NULL;
}

float box_pcg_eval_water(box_pcg_eval_t *ev, vec3 position, double *level)
{
    pcg_model_cache_t *cache = pcg_model_cache(ev);
    ecs_world_t *w = ev->world;
    if (!cache->water_ready) {
        ecs_iter_t it = ecs_each(w, TerrainWater);
        while (ecs_each_next(&it)) {
            const TerrainWater *water = ecs_field(&it, TerrainWater, 0);
            for (int i = 0; i < it.count; i++) {
                ecs_entity_t e = water[i].shape ? water[i].shape : it.entities[i];
                if (!ecs_is_alive(w, e) || ecs_has_id(w, it.entities[i], EcsPrefab)) {
                    continue;
                }
                pcg_water_body_t *body = ecs_vec_append_t(NULL, &cache->water, pcg_water_body_t);
                body->shape = pcg_shape(w, e, pcg_component(w, e, ecs_id(PcgSpan)));
                body->shape.water = water + i;
                body->margin = 0;
                if (body->shape.path) {
                    const pcg_line_t *lines = ecs_vec_first(&body->shape.lines);
                    for (int j = 0; j < ecs_vec_count(&body->shape.lines); j++) {
                        float widest = lines[j].width + fmaxf(0, lines[j].width_delta);
                        body->margin = fmaxf(body->margin,
                            pcg_water_width(water + i, body->shape.width, widest) * 0.5f);
                    }
                }
                if (body->shape.path && water[i].width <= 0 && ecs_get(w, e, Path3D)->closed) {
                    body->shape.closed = true;
                    body->shape.path = false;
                }
                body->level = water[i].height + (water[i].target == TargetPath ? 0 :
                    water[i].target == TargetGround ? pcg_surface(w, e, body->shape.pose) :
                    pcg_pose(w, it.entities[i]).y);
                body->terrain = e;
                while (body->terrain && !ecs_has(w, body->terrain, Terrain)) {
                    body->terrain = ecs_get_parent(w, body->terrain);
                }
            }
        }
        cache->water_ready = true;
    }
    float depth = 0;
    for (int i = 0; i < ecs_vec_count(&cache->water); i++) {
        const pcg_water_body_t *body = ecs_vec_get_t(&cache->water, pcg_water_body_t, i);
        const pcg_shape_t *shape = &body->shape;
        if (ecs_vec_count(&shape->lines) && (position[0] < shape->minx - body->margin ||
            position[0] > shape->maxx + body->margin || position[2] < shape->minz - body->margin ||
            position[2] > shape->maxz + body->margin)) {
            continue;
        }
        PcgNear q = pcg_near_shape(w, shape, position[0], position[2]);
        if (q.distance <= 0) {
            float y = body->level + (body->shape.water->target == TargetPath ? q.bottom : 0);
            float h = body->shape.path ? q.bottom : position[1], surface;
            if (body->terrain && pcg_height(w, body->terrain, position[0], position[2], &surface)) {
                h = surface;
            }
            if (y - h > depth) {
                depth = y - h;
                if (level) {
                    *level = y;
                }
            }
        }
    }
    return depth;
}

float box_pcg_water_sample(ecs_world_t *w, vec3 position, double *level)
{
    box_pcg_eval_t ev = { .world = w };
    float depth = box_pcg_eval_water(&ev, position, level);
    box_pcg_model_cache_fini(&ev);
    return depth;
}

float box_pcg_water(ecs_world_t *w, vec3 position)
{
    return box_pcg_water_sample(w, position, NULL);
}

PcgHit box_pcg_raycast(ecs_world_t *w, ecs_entity_t type, vec3 from, vec3 dir)
{
    PcgHit r = { .distance = FLT_MAX };
    ecs_vec_t entities = pcg_instances(w, type);
    for (int i = 0; i < ecs_vec_count(&entities); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&entities, ecs_entity_t, i);
        pcg_shape_t s = pcg_shape(w, e, pcg_component(w, e, type));
        PcgNear q = pcg_near_shape(w, &s, from[0], from[2]);
        if (dir[1] && q.distance <= 0) {
            float y = dir[1] < 0 ? q.top : q.bottom;
            const Shell *shell = ecs_get(w, e, Shell);
            if (dir[1] < 0 && shell && shell->roof && ecs_is_alive(w, shell->roof)) {
                const Roof *roof = ecs_get(w, shell->roof, Roof);
                pcg_pose_t local = pcg_local(s.pose, (pcg_pose_t){ .x = from[0], .z = from[2] });
                if (roof) {
                    y += box_roof_height(roof, local.x, local.z);
                }
            }
            float d = (y - from[1]) / dir[1];
            if (d >= 0 && d < r.distance) {
                r = (PcgHit){ true, { from[0] + dir[0] * d, y, from[2] + dir[2] * d },
                    { 0, dir[1] < 0 ? 1 : -1, 0 }, d, e };
            }
        }
        pcg_line_t ray = { from[0], from[2], dir[0] * 1e5f, dir[2] * 1e5f, 0, 0, 0 };
        for (int j = 0; j < ecs_vec_count(&s.lines); j++) {
            pcg_line_t l = *ecs_vec_get_t(&s.lines, pcg_line_t, j);
            float t, u;
            if (pcg_intersect(ray, l, &t, &u) && t * 1e5f < r.distance) {
                float d = t * 1e5f, y = from[1] + dir[1] * d;
                if (y >= q.bottom && y <= q.top) {
                    r = (PcgHit){ true, { from[0] + dir[0] * d, y, from[2] + dir[2] * d },
                        { -l.dz / l.length, 0, l.dx / l.length }, d, e };
                }
            }
        }
        ecs_vec_fini_t(NULL, &s.lines, pcg_line_t);
    }
    ecs_vec_fini_t(NULL, &entities, ecs_entity_t);
    return r;
}

PcgSeam box_pcg_seam(ecs_world_t *w, ecs_entity_t a, ecs_entity_t b)
{
    pcg_shape_t x = pcg_shape(w, a, pcg_component(w, a, ecs_id(PcgRegion)));
    pcg_shape_t y = pcg_shape(w, b, pcg_component(w, b, ecs_id(PcgRegion)));
    PcgSeam r = { 0 };
    for (int i = 0; i < ecs_vec_count(&x.lines); i++) {
        pcg_line_t l = *ecs_vec_get_t(&x.lines, pcg_line_t, i);
        for (int j = 0; j < ecs_vec_count(&y.lines); j++) {
            pcg_line_t m = *ecs_vec_get_t(&y.lines, pcg_line_t, j);
            float t, u;
            if (pcg_intersect(l, m, &t, &u)) {
                float px = l.x + t * l.dx, pz = l.z + t * l.dz;
                if (r.found) {
                    r.length = fmaxf(r.length, hypotf(px - r.position[0], pz - r.position[2]));
                } else {
                    r = (PcgSeam){ true, { px, x.pose.y, pz }, 0,
                        fminf(x.pose.y + x.height, y.pose.y + y.height),
                        fmaxf(x.pose.y + x.height, y.pose.y + y.height) };
                }
            }
        }
    }
    ecs_vec_fini_t(NULL, &x.lines, pcg_line_t);
    ecs_vec_fini_t(NULL, &y.lines, pcg_line_t);
    return r;
}

void box_pcg_kind_clear(box_pcg_kind_t *kind)
{
    for (int i = 0; i < ecs_vec_count(&kind->instances); i++) {
        pcg_shape_t *s = ecs_vec_get_t(&kind->instances, pcg_shape_t, i);
        ecs_vec_fini_t(NULL, &s->lines, pcg_line_t);
    }
    ecs_vec_fini_t(NULL, &kind->instances, pcg_shape_t);
    ecs_vec_init_t(NULL, &kind->instances, pcg_shape_t, 0);
}

static void pcg_kind_changed(box_pcg_world_t *pw, int32_t index, const pcg_shape_t *s)
{
    bool lines = ecs_vec_count(&s->lines) != 0;
    double rect[] = {
        (lines ? s->minx : s->pose.x) - s->radius,
        (lines ? s->minz : s->pose.z) - s->radius,
        (lines ? s->maxx : s->pose.x) + s->radius,
        (lines ? s->maxz : s->pose.z) + s->radius
    };
    box_pcg_changed(pw, 1ull << index, rect);
}

static void pcg_kind_diff(box_pcg_world_t *pw, int32_t index, const ecs_vec_t *next)
{
    const ecs_vec_t *before = &pw->kinds[index].instances;
    const pcg_shape_t *old = ecs_vec_first(before), *now = ecs_vec_first(next);
    ecs_map_t positions;
    ecs_map_init(&positions, NULL);
    for (int i = 0; i < ecs_vec_count(before); i++) {
        *ecs_map_ensure(&positions, old[i].e) = i;
    }
    for (int i = 0; i < ecs_vec_count(next); i++) {
        const ecs_map_val_t *at = ecs_map_get(&positions, now[i].e);
        if (at) {
            const pcg_shape_t *prev = old + *at;
            ecs_map_remove(&positions, now[i].e);
            if (prev->revision == now[i].revision) {
                continue;
            }
            pcg_kind_changed(pw, index, prev);
        }
        pcg_kind_changed(pw, index, now + i);
    }
    ecs_map_iter_t it = ecs_map_iter(&positions);
    while (ecs_map_next(&it)) {
        pcg_kind_changed(pw, index, old + ecs_map_value(&it));
    }
    ecs_map_fini(&positions);
}

void box_pcg_kind_refresh(const ecs_world_t *w, box_pcg_world_t *pw, int32_t index)
{
    box_pcg_kind_t *kind = &pw->kinds[index];
    ecs_vec_t entities = pcg_instances(w, kind->entity);
    if (!pw->refresh && pcg_kind_matches(kind, &entities)) {
        ecs_vec_fini_t(NULL, &entities, ecs_entity_t);
        return;
    }
    ecs_vec_t next;
    ecs_vec_init_t(NULL, &next, pcg_shape_t, ecs_vec_count(&entities));
    kind->measured = true;
    kind->bounds[0] = kind->bounds[1] = FLT_MAX;
    kind->bounds[2] = kind->bounds[3] = -FLT_MAX;
    uint64_t h = BOX_HASH_SEED;
    for (int i = 0; i < ecs_vec_count(&entities); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&entities, ecs_entity_t, i);
        pcg_shape_t s = pcg_shape(w, e, pcg_component(w, e, kind->entity));
        pcg_watch_input(w, &pw->inputs, e);
        kind->measured &= !s.geometry;
        uint64_t rev = BOX_HASH_SEED;
        rev = box_hash_bytes(rev, &s.e, sizeof(s.e));
        rev = box_hash_bytes(rev, &s.pose, sizeof(s.pose));
        rev = box_hash_bytes(rev, &s.width, sizeof(float));
        rev = box_hash_bytes(
            rev, ecs_vec_first(&s.lines), ecs_vec_count(&s.lines) * sizeof(pcg_line_t));
        const PathPoints *pp = ecs_get(w, e, PathPoints);
        if (pp) {
            rev = box_hash_bytes(
                rev, ecs_vec_first(&pp->points), ecs_vec_count(&pp->points) * sizeof(PathPoint));
        }
        rev = box_hash_bytes(rev, &s.path, sizeof(s.path));
        s.revision = box_hash_bytes(rev, &s.closed, sizeof(s.closed));
        h = box_hash_bytes(h, &s.revision, sizeof(s.revision));
        float radius = fmaxf(0, s.width) / 2;
        for (int j = 0; s.path && j < ecs_vec_count(&s.lines); j++) {
            const pcg_line_t *line = ecs_vec_get_t(&s.lines, pcg_line_t, j);
            radius = fmaxf(radius, (line->width + fmaxf(0, line->width_delta)) / 2);
        }
        s.radius = radius;
        bool lines = ecs_vec_count(&s.lines) != 0;
        kind->bounds[0] = fmin(kind->bounds[0], (lines ? s.minx : s.pose.x) - radius);
        kind->bounds[1] = fmin(kind->bounds[1], (lines ? s.minz : s.pose.z) - radius);
        kind->bounds[2] = fmax(kind->bounds[2], (lines ? s.maxx : s.pose.x) + radius);
        kind->bounds[3] = fmax(kind->bounds[3], (lines ? s.maxz : s.pose.z) + radius);
        *ecs_vec_append_t(NULL, &next, pcg_shape_t) = s;
    }
    ecs_vec_fini_t(NULL, &entities, ecs_entity_t);
    if (kind->shape_hash && kind->shape_hash != h) {
        pcg_kind_diff(pw, index, &next);
    }
    box_pcg_kind_clear(kind);
    kind->instances = next;
    kind->shape_hash = h;
}

static float pcg_shape_distance_xz(const pcg_shape_t *s, float x, float z)
{
    int count = ecs_vec_count(&s->lines);
    if (!count) {
        return hypotf(x - s->pose.x, z - s->pose.z);
    }
    const pcg_line_t *lines = ecs_vec_first(&s->lines);
    float squared = FLT_MAX, width = 0;
    bool inside = false;
    for (int i = 0; i < count; i++) {
        const pcg_line_t *l = &lines[i];
        if (s->closed && (l->z > z) != (l->z + l->dz > z) &&
            x < l->x + (z - l->z) * l->dx / l->dz) {
            inside = !inside;
        }
        float t = pcg_project(l, x, z);
        float dx = x - l->x - t * l->dx, dz = z - l->z - t * l->dz;
        float d = dx * dx + dz * dz;
        if (d < squared) {
            squared = d;
            width = l->width + t * l->width_delta;
        }
    }
    float d = sqrtf(squared);
    return s->path ? d - width * 0.5f : inside ? -d : d;
}

float box_pcg_kind_distance(
    const ecs_world_t *w, const box_pcg_kind_t *kind, ecs_entity_t skip, float x, float z, float limit)
{
    const pcg_shape_t *s = ecs_vec_first(&kind->instances);
    float best = FLT_MAX;
    for (int i = 0; i < ecs_vec_count(&kind->instances); i++) {
        float reach = fminf(best, limit) + s[i].radius + 0.001f;
        if (ecs_vec_count(&s[i].lines) &&
            (s[i].minx - x > reach || x - s[i].maxx > reach ||
                s[i].minz - z > reach || z - s[i].maxz > reach)) {
            continue;
        }
        if (s[i].e == skip || !ecs_is_alive(w, s[i].e)) {
            continue;
        }
        best = fminf(best, pcg_shape_distance_xz(s + i, x, z));
        if (best <= 0) {
            break;
        }
    }
    return best;
}

static const box_pcg_shape_t *pcg_clip_shape(box_pcg_eval_t *ev, ecs_entity_t e)
{
    pcg_model_cache_t *cache = pcg_model_cache(ev);
    for (int i = 0; i < ecs_vec_count(&cache->clips); i++) {
        const pcg_clip_t *clip = ecs_vec_get_t(&cache->clips, pcg_clip_t, i);
        if (clip->entity == e) {
            return &clip->shape;
        }
    }
    pcg_clip_t *clip = ecs_vec_append_t(NULL, &cache->clips, pcg_clip_t);
    clip->entity = e;
    box_pcg_shape_init(ev->world, e, 0, &clip->shape);
    return &clip->shape;
}

bool box_pcg_when_model(box_pcg_eval_t *ev, const box_pcg_when_t *when, float x, float z)
{
    const PcgArea *a = ev->area ? ecs_get(ev->world, ev->area, PcgArea) : NULL;
    if (a && a->exclusive) {
        ecs_iter_t it = ecs_each(ev->world, PcgArea);
        while (ecs_each_next(&it)) {
            const PcgArea *areas = ecs_field(&it, PcgArea, 0);
            for (int i = 0; i < it.count; i++) {
                const PcgArea *b = areas + i;
                if (!b->exclusive || b->order > a->order ||
                    (b->order == a->order && it.entities[i] >= ev->area)) {
                    continue;
                }
                ecs_entity_t other = b->shape ? b->shape : it.entities[i];
                pcg_shape_t shape =
                    pcg_shape(ev->world, other, pcg_component(ev->world, other, ecs_id(PcgRegion)));
                bool inside = pcg_near_shape(ev->world, &shape, x, z).distance <= 0;
                ecs_vec_fini_t(NULL, &shape.lines, pcg_line_t);
                if (inside) {
                    ecs_iter_fini(&it);
                    return false;
                }
            }
        }
    }
    if (when->within && box_pcg_shape_distance(pcg_clip_shape(ev, when->within), x, z) > 0) {
        return false;
    }
    if (when->check_water) {
        float d = box_pcg_eval_water(ev, (vec3){ x, 0, z }, NULL);
        if (d < when->water.min || (when->water.max >= when->water.min && d > when->water.max)) {
            return false;
        }
    }
    if (when->claims) {
        ecs_iter_t it = ecs_each(ev->world, PcgOccupied);
        while (ecs_each_next(&it)) {
            const PcgOccupied *c = ecs_field(&it, PcgOccupied, 0);
            for (int i = 0; i < it.count; i++) {
                pcg_pose_t q = pcg_local(c[i].pose, (pcg_pose_t){ .x = x, .z = z });
                if (fabsf(q.x) < c[i].width / 2 && fabsf(q.z) < c[i].depth / 2) {
                    ecs_iter_fini(&it);
                    return false;
                }
            }
        }
    }
    return true;
}

static ecs_value_t pcg_choice(
    const ecs_world_t *w, ecs_value_t value, int seed, PcgPlacement *placement)
{
    ecs_entity_t t = pcg_target(value);
    if (t && ecs_has_id(w, t, PcgRule)) {
        ecs_iter_t it = ecs_children(w, t);
        const PcgPlace *p = ecs_get(w, t, PcgPlace);
        while (ecs_children_next(&it)) {
            for (int i = 0; i < it.count && !p; i++) {
                p = ecs_get(w, it.entities[i], PcgPlace);
            }
        }
        if (p) {
            if (placement) {
                *placement = p->placement;
            }
            float sum = 0;
            for (int i = 0; i < BOX_PCG_ITEMS && pcg_target(p->items[i].emit); i++) {
                sum += p->items[i].weight == 0 ? 1 : fmaxf(0, p->items[i].weight);
            }
            float f = box_pcg_rand(seed, 29) * sum;
            for (int i = 0; i < BOX_PCG_ITEMS && pcg_target(p->items[i].emit); i++) {
                f -= p->items[i].weight == 0 ? 1 : fmaxf(0, p->items[i].weight);
                if (f <= 0 && p->items[i].weight >= 0) {
                    return p->items[i].emit;
                }
            }
        }
        return (ecs_value_t){ 0 };
    }
    return value;
}

static void pcg_path_set(
    ecs_world_t *w, ecs_entity_t e, const Path3D *path, const PathPoints *points)
{
    const Path3D *old = ecs_get(w, e, Path3D);
    int n = ecs_vec_count(&path->segments);
    if (!old || old->closed != path->closed || old->closing != path->closing || old->quadratic_ends != path->quadratic_ends ||
        memcmp(old->start, path->start, sizeof(vec3)) ||
        ecs_vec_count(&old->segments) != n ||
        memcmp(ecs_vec_first(&old->segments), ecs_vec_first(&path->segments),
            n * sizeof(PathSegment3D))) {
        ecs_set_ptr(w, e, Path3D, path);
    }
    const PathPoints *prev = ecs_get(w, e, PathPoints);
    n = ecs_vec_count(&points->points);
    if (!prev || ecs_vec_count(&prev->points) != n ||
        (n && memcmp(ecs_vec_first(&prev->points), ecs_vec_first(&points->points),
                  n * sizeof(PathPoint)))) {
        ecs_set_ptr(w, e, PathPoints, points);
    }
}

static void pcg_segment(ecs_world_t *w, ecs_entity_t e, PcgSection a, PcgSection b, float yaw)
{
    pcg_pose_t p = pcg_local((pcg_pose_t){ a.position[0], a.position[1], a.position[2], yaw },
        (pcg_pose_t){ b.position[0], b.position[1], b.position[2], 0 });
    Path3D path = { 0 };
    PathPoints pp = { 0 };
    ecs_vec_init_t(NULL, &path.segments, PathSegment3D, 0);
    ecs_vec_init_t(NULL, &pp.points, PathPoint, 0);
    *ecs_vec_append_t(NULL, &path.segments, PathSegment3D) =
        (PathSegment3D){ .end = { p.x, p.y, p.z } };
    *ecs_vec_append_t(NULL, &pp.points, PathPoint) = (PathPoint){ a.width, a.height };
    *ecs_vec_append_t(NULL, &pp.points, PathPoint) = (PathPoint){ b.width, b.height };
    pcg_path_set(w, e, &path, &pp);
    ecs_vec_fini_t(NULL, &path.segments, PathSegment3D);
    ecs_vec_fini_t(NULL, &pp.points, PathPoint);
}

void box_pcg_place_value(ecs_world_t *w, ecs_entity_t child, const box_pcg_placement_t *pl)
{
    ecs_entity_t e = pl->production, t = pl->prefab;
    ecs_value_t value = { 0 };
    const PcgPlace *place = e ? ecs_get(w, e, PcgPlace) : NULL;
    const PcgScatter *sc = e ? ecs_get(w, e, PcgScatter) : NULL;
    const PcgCluster *cl = e ? ecs_get(w, e, PcgCluster) : NULL;
    const PcgAlong *along = e ? ecs_get(w, e, PcgAlong) : NULL;
    if (place) {
        value = place->items[pl->item].emit;
    } else if (sc || cl) {
        value = sc ? sc->emit : cl->emit;
    } else if (along) {
        value = pl->item == -2 ? along->segment
                : pl->item < 0 ? along->joint
                               : along->items[pl->item].emit;
        value = pcg_choice(w, value, pl->choice_seed, NULL);
    }
    int seed = (int)(pl->id & 0x7fffffff);
    if (box_pcg_derived(w, t, ecs_id(PcgRegion)) && pl->width > 0) {
        PcgRegion r = { .footprint = box_pcg_rect(pl->width, pl->depth),
            .width = pl->width,
            .depth = pl->depth,
            .seed = seed };
        if (value.ptr && value.type == t) {
            r.round = ((PcgRegion *)value.ptr)->round;
        }
        box_pcg_instantiate(w, child, t, value, ecs_id(PcgRegion), &r);
        ecs_vec_fini_t(NULL, &r.footprint, PlanPoint);
    } else if (along && pl->item == -2) {
        pcg_segment(w, child, pl->start, pl->end, pl->r.y);
        const box_path_arc_t *arc = box_path_arc_get(w, child);
        PcgSpan span = { arc ? arc->total : 0, pl->start.width,
            fmaxf(pl->start.width, pl->end.width), seed };
        box_pcg_instantiate(w, child, t, value, ecs_id(PcgSpan), &span);
    } else {
        PcgSocket socket = { pl->start.width, pl->start.height, pl->index, seed };
        box_pcg_instantiate(w, child, t, value, ecs_id(PcgSocket), &socket);
    }
}

static void pcg_path_put(box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem,
    const PcgAlong *c,
    pcg_pose_t base,
    PcgSection a,
    PcgSection *b,
    int index,
    uint64_t id,
    float offset,
    float angle,
    bool joint,
    bool ground)
{
    int seed = (int)(id & 0x7fffffff);
    float pick = box_pcg_rand(seed, 4) * prod->place.weight;
    int k = 0;
    for (; k < BOX_PCG_ALONG_ITEMS - 1 && prod->place.items[k].prefab; k++) {
        pick -= prod->place.items[k].weight;
        if (pick <= 0) {
            break;
        }
    }
    float dir = a.yaw + angle;
    pcg_pose_t q =
        pcg_transform(base, (pcg_pose_t){ a.position[0] + offset * sinf(dir), a.position[1],
                                a.position[2] + offset * cosf(dir), dir });
    if (q.x < ev->own[0] || q.z < ev->own[1] || q.x >= ev->own[2] || q.z >= ev->own[3]) {
        return;
    }
    for (int j = 0; j <= (b != NULL); j++) {
        ecs_value_t item = j ? c->segment : joint ? c->joint : c->items[k].emit;
        ecs_value_t value = pcg_choice(ev->world, item, seed, NULL);
        if (!pcg_target(value)) {
            continue;
        }
        box_pcg_elem_t p = {
            .x = q.x, .z = q.z, .id = j ? box_pcg_hash(id, 0, 1) : id, .in = elem->in
        };
        int count = ecs_vec_count(ev->out);
        uint64_t kinds = j ? 0 : joint ? prod->joint_kinds : prod->place.item_kinds[k];
        float yaw = q.yaw;
        pcg_pose_t end = { 0 };
        if (j) {
            end = pcg_transform(
                base, (pcg_pose_t){ b->position[0] + offset * sinf(b->yaw), b->position[1],
                          b->position[2] + offset * cosf(b->yaw), b->yaw });
            yaw = atan2f(q.z - end.z, end.x - q.x);
        }
        box_pcg_put(ev, prod, &p, pcg_target(value), j ? -2 : joint ? -1 : k, kinds, yaw, 1);
        if (count == ecs_vec_count(ev->out)) {
            continue;
        }
        box_pcg_placement_t *pl = ecs_vec_last_t(ev->out, box_pcg_placement_t);
        pl->choice_seed = seed;
        pl->index = index;
        pl->start = a;
        if (!ground && !c->placement.water) {
            pl->p.y = q.y - c->placement.sink;
        }
        if (j) {
            pl->end = *b;
            glm_vec3_copy((vec3){ q.x, q.y, q.z }, pl->start.position);
            glm_vec3_copy((vec3){ end.x, end.y, end.z }, pl->end.position);
        }
    }
}

#include "path_ranges.inl"

bool box_pcg_path_items(box_pcg_eval_t *ev, const box_pcg_prod_t *prod, const box_pcg_elem_t *elem)
{
    ecs_entity_t e = ev->shape_entity;
    ecs_world_t *w = ev->world;
    ecs_entity_t type = pcg_component(w, e, ecs_id(PcgSpan));
    if (!type || !prod->entity || !ecs_has(w, e, Path3D)) {
        return false;
    }
    const PcgAlong *c = ecs_get(w, prod->entity, PcgAlong);
    const box_path_arc_t *arc = box_path_arc_get(w, e);
    if (!c || !arc || !arc->valid || !arc->count || c->mode == AlongFit) {
        return false;
    }
    double bounds[4];
    memcpy(bounds, ev->own, sizeof(bounds));
    if (prod->has_when && prod->when.within &&
        !(ev->stage == BOX_PCG_REGIONS && box_pcg_when_deferred(prod))) {
        const box_pcg_shape_t *mask = pcg_clip_shape(ev, prod->when.within);
        if (!mask->valid) {
            return true;
        }
        for (int i = 0; i < 2; i++) {
            double pad = 0.001 + 32 * FLT_EPSILON *
                (fabs(mask->bounds[i]) + fabs(mask->bounds[i + 2]));
            bounds[i] = fmax(bounds[i], mask->bounds[i] - pad);
            bounds[i + 2] = fmin(bounds[i + 2], mask->bounds[i + 2] + pad);
            if (bounds[i] > bounds[i + 2]) {
                return true;
            }
        }
    }
    pcg_sections_t sections = pcg_sections(w, e, arc, type);
    pcg_pose_t base = pcg_pose(w, e);
    float spacing = c->spacing > 0 ? c->spacing : 1;
    int n = c->mode == AlongPoints
                ? arc->count
                : (int)glm_clamp(c->mode == AlongDivide ? ceilf(arc->total / spacing)
                                                        : roundf(arc->total / spacing),
                      1, BOX_PCG_MAX_CANDIDATES);
    float step = arc->total / n;
    bool sides = c->offset.min || c->offset.max || c->caps;
    pcg_path_ranges_t ranges = { .limit = n, .step = step };
    pcg_path_ranges(bounds, &sections, c, base, &ranges);
    for (int k = 0; k < ranges.count; k++) {
        for (int i = ranges.first[k]; i <= ranges.last[k] && i < BOX_PCG_MAX_CANDIDATES; i++) {
            if (i == n && (arc->closed || c->mode == AlongSpacing)) {
                break;
            }
            float d = c->mode == AlongPoints ? arc->anchors[i]
                                             : (i + (c->mode == AlongSpacing ? 0.5f : 0)) * step;
            for (int side = 0; side < 1 + sides; side++) {
                uint64_t id = box_pcg_hash(elem->id, prod->index, i * 2 + side);
                int seed = (int)(id & 0x7fffffff);
                if (box_pcg_rand(seed, 1) >= c->chance) {
                    continue;
                }
                float station = d;
                if (c->jitter.max) {
                    station +=
                        (glm_lerp(c->jitter.min, c->jitter.max, box_pcg_rand(seed, 2)) - 0.5f) * step;
                }
                PcgSection a = pcg_section_at(&sections, station), b;
                float off = c->inset + (sides ? (a.width / 2 + glm_lerp(c->offset.min, c->offset.max,
                                                                   box_pcg_rand(seed, 3))) *
                                                    (side ? -1 : 1)
                                              : 0);
                bool segment = i < n && pcg_target(c->segment);
                if (segment) {
                    b = pcg_section_at(&sections,
                        c->mode == AlongPoints ? arc->anchors[i + 1] : fminf(arc->total, d + step));
                }
                pcg_path_put(
                    ev, prod, elem, c, base, a, segment ? &b : NULL, i, id, off, 0, false, sides);
            }
        }
    }
    if (prod->joint) {
        for (int i = !arc->closed; i < arc->count; i++) {
            PcgSection a = pcg_section_at(&sections, arc->anchors[i]);
            uint64_t id = box_pcg_hash(elem->id, prod->index, 0x100000000ull + i);
            pcg_path_put(ev, prod, elem, c, base, a, NULL, i, id, c->inset, 0, true, false);
        }
    }
    for (int end = 0; c->caps && !arc->closed && end < 2; end++) {
        PcgSection a = pcg_section_at(&sections, end ? arc->total : 0);
        int count =
            (int)glm_clamp(roundf(GLM_PI * a.width / (2 * spacing)), 1, BOX_PCG_MAX_CANDIDATES);
        for (int i = 0; i < count; i++) {
            uint64_t id = box_pcg_hash(elem->id, prod->index, 0x200000000ull + 2 * i + end);
            int seed = (int)(id & 0x7fffffff);
            if (box_pcg_rand(seed, 1) >= c->chance) {
                continue;
            }
            float f = c->jitter.max ? glm_lerp(c->jitter.min, c->jitter.max, box_pcg_rand(seed, 2))
                                    : 0.5f;
            float angle = (end ? 1 : -1) * GLM_PI * (i + f) / count;
            float off = a.width / 2 + glm_lerp(c->offset.min, c->offset.max, box_pcg_rand(seed, 3));
            pcg_path_put(ev, prod, elem, c, base, a, NULL, i, id, off, angle, false, true);
        }
    }
    return true;
}
