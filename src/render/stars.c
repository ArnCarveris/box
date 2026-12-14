/**
 * @file render/stars.c
 * @brief Gives every lit 3D view the StarFields of its scene.
 *
 * The fields are collected once per frame by entity id; a lit view with a perspective camera
 * with a depth range gets those of the scene of its camera.
 *
 * The stars are not in the packet: the shader generates star i of a field from a hash of i and
 * the seed.
 */

#include "render.h"
#include "packet_atmosphere.h"
#include "atmosphere.h"
#include "portal_marks.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>

/** Pi */
#define BOX_STAR_PI (3.14159265358979f)

/** A StarField of this frame */
typedef struct box_star_field_t {
    ecs_entity_t scene;     /**< Scene root of the field, 0 for the default scene */
    box_render_star_field_t record; /**< Its record */
} box_star_field_t;

struct box_render_stars_t {
    ecs_query_t *query;     /**< Entities with StarField, their transform and scene */
    ecs_vec_t fields;       /**< box_star_field_t, the star fields of this frame */
};

/** Singleton that owns the state of the star field extract */
typedef struct RenderStars {
    box_render_stars_t *state; /**< The state */
} RenderStars;

static ECS_COMPONENT_DECLARE(RenderStars);

/** Order star fields by the id of their entity.
 *
 * @param a The first field
 * @param b The second field
 * @return Negative when a comes first
 */
static int box_star_cmp(
    const void *a,
    const void *b)
{
    const box_star_field_t *x = a, *y = b;

    return (x->record.entity > y->record.entity) - (x->record.entity < y->record.entity);
}

/** Clamp a value to a range, NaN to the low end.
 *
 * @param v The value
 * @param lo Low end
 * @param hi High end
 * @return The clamped value
 */
static float box_star_clamp(
    float v,
    float lo,
    float hi)
{
    return v >= lo ? (v <= hi ? v : hi) : lo;
}

void box_render_star_record(
    const StarField *field,
    const WorldTransform *transform,
    ecs_entity_t entity,
    box_render_star_field_t *out)
{
    int32_t k;
    ecs_os_memset_t(out, 0, box_render_star_field_t);
    for (k = 0; k < 3; k ++) {
        vec3 axis = {0, 0, 0};
        axis[k] = 1.0f;
        if (transform) {
            vec3 column;
            glm_vec3_copy(ECS_CONST_CAST(float*, transform->basis[k]), column);
            if (glm_vec3_norm(column) > 1e-12f) {
                glm_vec3_normalize_to(column, axis);
            }
        }

        glm_vec3_copy(axis, out->rotation[k]);
    }

    out->count = field->count < 0 ? 0 :
        (field->count > BOX_STAR_FIELD_MAX ? BOX_STAR_FIELD_MAX : field->count);
    out->seed = field->seed;
    out->brightness = box_star_clamp(field->brightness, 0.0f, FLT_MAX);
    out->falloff = box_star_clamp(field->falloff, 0.0f, FLT_MAX);
    out->size = box_star_clamp(field->size, 0.0f, FLT_MAX);
    out->temperature_min = box_star_clamp(field->temperature_min, 1000.0f, 40000.0f);
    out->temperature_max = box_star_clamp(field->temperature_max, out->temperature_min,
        40000.0f);
    out->saturation = box_star_clamp(field->saturation, 0.0f, 1.0f);
    out->band = box_star_clamp(field->band, 0.0f, 1.0f);
    out->band_width = box_star_clamp(field->band_width, 0.0f, 180.0f) * BOX_STAR_PI / 180.0f;
    out->entity = entity;
}

/** Collect the StarField of every entity with its scene, by entity id.
 *
 * @param world The world
 * @param s The star state
 */
static void box_star_collect(
    ecs_world_t *world,
    box_render_stars_t *s)
{
    ecs_vec_clear(&s->fields);
    ecs_iter_t it = ecs_query_iter(world, s->query);
    while (ecs_query_next(&it)) {
        const StarField *fields = ecs_field(&it, StarField, 0);
        const WorldTransform *transforms = ecs_field(&it, WorldTransform, 1);
        bool spread = box_transform_spread(world, it.table);
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            box_star_field_t *f = ecs_vec_append_t(NULL, &s->fields, box_star_field_t);
            f->scene = box_view_scene_field(&it, 2, i);
            WorldTransform buf;
            const WorldTransform *t = spread
                ? box_transform_spread_world(world, it.entities[i], &buf)
                : transforms ? &transforms[i] : NULL;
            box_render_star_record(&fields[i], t, it.entities[i], &f->record);
        }
    }

    if (ecs_vec_count(&s->fields) > 1) {
        qsort(ecs_vec_first(&s->fields), (size_t)ecs_vec_count(&s->fields),
            sizeof(box_star_field_t), box_star_cmp);
    }
}

/** Give every lit view with a perspective camera with a depth range the StarFields of the scene
 * of its camera, by entity id, after the records of the views before. A StarField with count 0
 * is left out. Views without a view entity and captures get none.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractStarFields(
    ecs_iter_t *it)
{
    box_render_stars_t *s = it->ctx;
    ecs_world_t *world = it->world;
    box_render_packet_t *p = box_render_packet(world);
    const box_star_field_t *fields = NULL;
    int32_t i, j, count = ecs_vec_count(&p->views), field_count = 0;
    box_star_collect(world, s);
    fields = ecs_vec_first_t(&s->fields, box_star_field_t);
    field_count = ecs_vec_count(&s->fields);
    for (i = 0; i < count; i ++) {
        box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
        v->star_first = ecs_vec_count(&p->star_fields);
        v->star_count = 0;
        if (!field_count || !v->view || !v->light_settings.enabled || v->camera_data.ortho ||
            !box_camera_has_depth(&v->camera_data) || !box_render_portal_outdoors(v))
        {
            continue;
        }

        for (j = 0; j < field_count; j ++) {
            if (fields[j].scene != v->scene || !fields[j].record.count) {
                continue;
            }

            *ecs_vec_append_t(NULL, &p->star_fields, box_render_star_field_t) =
                fields[j].record;
            box_render_packet_use(p, BOX_RENDER_SHADER_STAR_FIELD);
            v->star_count ++;
        }
    }
}

/** Free the state of the star field extract.
 *
 * @param ctx The state
 */
static void box_stars_free(
    void *ctx)
{
    box_render_stars_t *s = ctx;
    ecs_vec_fini_t(NULL, &s->fields, box_star_field_t);
    ecs_os_free(s);
}

void box_render_stars_init(
    ecs_world_t *world)
{
    box_render_stars_t *result = ecs_os_calloc_t(box_render_stars_t);
    ecs_vec_init_t(NULL, &result->fields, box_star_field_t, 0);
    result->query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "RenderStarFields" }),
        .terms = {
            { .id = ecs_id(StarField), .inout = EcsIn },
            { .id = ecs_id(WorldTransform), .inout = EcsIn, .oper = EcsOptional },
            {
                .id = ecs_id(Scene),
                .src.id = EcsSelf | EcsUp,
                .trav = EcsChildOf,
                .inout = EcsInOutNone,
                .oper = EcsOptional
            }
        },
        .cache_kind = EcsQueryCacheAuto
    });

    ECS_COMPONENT_DEFINE(world, RenderStars);
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.StarFields" }),
        .phase = RenderExtract,
        .run = BoxRenderExtractStarFields,
        .ctx = result
    });
    box_state_hooks(world, RenderStars, box_stars_free);
    ecs_singleton_set(world, RenderStars, { result });
}
