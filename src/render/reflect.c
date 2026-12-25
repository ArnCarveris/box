/**
 * @file render/reflect.c
 * @brief Reflection probe registry of every scene with ReflectionBake, its probe buffers and
 * the captures that fill its cubemap array.
 *
 * Each probe of a scene keeps its cubemap slot while it is resident; the resident probes are
 * uploaded to the reflection probe buffer of the scene in blend order when they change. Every
 * frame the uncaptured resident probes are captured as budget_ms allows, the scene probe first.
 *
 * A probe is queued for a new capture when what it shows changes: a static shape recorded by
 * bake_change.c reaches one of its boxes, a light changes in its range, the light bake shows a
 * new pass, or the probe moves (in the frame of the mover that carries it, if one does).
 */

#include "reflect.h"
#include "lights.h"
#include "packet_light.h"
#include "packet_probe.h"
#include "portal_lights.h"
#include "stats.h"
#include "../spatial/spatial.h"
#include "../portal/portal.h"
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/** Face edge of a probe cubemap in texels at least */
#define BOX_REFLECT_RESOLUTION_MIN (8)

/** Face edge of a probe cubemap in texels at most */
#define BOX_REFLECT_RESOLUTION_MAX (512)

/** Error of a ReflectionBake whose resolution is out of range */
#define BOX_REFLECT_RESOLUTION_ERROR "resolution must be 8 to 512"

/** Half size of the influence box of the scene probe, beyond any scene */
#define BOX_REFLECT_SCENE_EXTENT (1e6f)

/** Probes a reflection probe buffer holds at least */
#define BOX_REFLECT_MIN_CAPACITY (4)

/** Cubemap faces of a probe, each a layer of the cubemap array */
#define BOX_REFLECT_FACES (6)

/** Probes captured per scene and frame at most outside a headless run */
#define BOX_REFLECT_FRAME_MAX (64)

/** A probe ranked for a slot or for the blend order */
typedef struct box_reflect_rank_t {
    int32_t index;          /**< Index of the probe in the probes of its scene */
    int32_t priority;       /**< ReflectionProbe.priority */
    bool scene;             /**< The probe is the scene probe */
    float distance;         /**< Squared distance to the nearest camera of the scene */
    float volume;           /**< Volume of the influence box */
    ecs_entity_t entity;    /**< Entity of the probe, the last tie break */
} box_reflect_rank_t;

/** Main thread state of the reflection probe extract */
typedef struct box_render_reflect_t {
    ecs_query_t *bakes;     /**< Entities with ReflectionBake and their scene */
    ecs_query_t *probes;    /**< Entities with ReflectionProbe, their transform and scene */
    box_probe_scenes_t scenes; /**< box_reflect_scene_t, the probes of each scene */
    ecs_vec_t ranks;        /**< box_reflect_rank_t, scratch of the rankings */
    box_render_bake_t *bake; /**< State of the bake extract, looked up once */
    const void *lights_state; /**< State of the light extract, looked up once */
    ecs_map_t light_map;    /**< Light entity to its index in a light record, scratch */
    uint32_t stamp;         /**< Count of the extracts, the stamp of the probes seen in this one */
    dvec3 origin;           /**< Render origin of the extract: the probes are kept relative to
                             *   the origin of the world and sent relative to it */
} box_render_reflect_t;

/** Singleton that owns the state of the reflection probe extract */
typedef struct RenderReflect {
    box_render_reflect_t *state; /**< The state */
} RenderReflect;

static ECS_COMPONENT_DECLARE(RenderReflect);

/** Private component of a ReflectionProbe with the place of its probe, added with it */
typedef struct RenderReflectProbe {
    ecs_entity_t scene;     /**< Scene root of the scene that holds the probe, 0 for none */
    int32_t index;          /**< Index of the probe in the probes of that scene */
} RenderReflectProbe;

static ECS_COMPONENT_DECLARE(RenderReflectProbe);

/** Find the probes of a scene.
 *
 * @param r The state
 * @param scene The scene root
 * @return The scene, NULL when it has no ReflectionBake
 */
static box_reflect_scene_t* box_reflect_find(
    const box_render_reflect_t *r,
    ecs_entity_t scene)
{
    return box_probe_scenes_find(&r->scenes, scene);
}

/** Prepare what the entry of a new scene owns.
 *
 * @param base The scene
 */
static void box_reflect_scene_init(
    box_probe_scene_t *base)
{
    box_reflect_scene_t *s = (box_reflect_scene_t*)base;
    s->scene_index = -1;
    s->previous = -1;
    ecs_vec_init_t(NULL, &s->probes, box_reflect_probe_t, 0);
    ecs_vec_init_t(NULL, &s->slots, uint8_t, 0);
    ecs_vec_init_t(NULL, &s->list, box_render_reflection_probe_t, 0);
    ecs_vec_init_t(NULL, &s->sent_list, box_render_reflection_probe_t, 0);
    box_bake_light_record_init(&s->record);
}

/** Free what the entry of a scene owns.
 *
 * @param base The scene
 */
static void box_reflect_scene_fini(
    box_probe_scene_t *base)
{
    box_reflect_scene_t *s = (box_reflect_scene_t*)base;
    ecs_vec_fini_t(NULL, &s->probes, box_reflect_probe_t);
    ecs_vec_fini_t(NULL, &s->slots, uint8_t);
    ecs_vec_fini_t(NULL, &s->list, box_render_reflection_probe_t);
    ecs_vec_fini_t(NULL, &s->sent_list, box_render_reflection_probe_t);
    box_bake_light_record_fini(&s->record);
}

/** Give a scene the handle its reflection probe buffer and its cubemap array share.
 *
 * @param r The state
 * @param s The scene
 */
static void box_reflect_handle(
    box_render_reflect_t *r,
    box_reflect_scene_t *s)
{
    if (!s->buffer) {
        s->buffer = box_render_handles_take(&r->scenes.handles);
    }
}

/** Destroy the reflection probe buffer and the cubemap array of a scene and free its handle.
 *
 * @param handles The reflection probe buffer handles
 * @param p The packet, receives the destroy of the buffer
 * @param base The scene
 */
static void box_reflect_release(
    box_render_handles_t *handles,
    box_render_packet_t *p,
    box_probe_scene_t *base)
{
    box_reflect_scene_t *s = (box_reflect_scene_t*)base;
    if (s->buffer) {
        if (s->capacity) {
            box_render_packet_resource(p, BOX_RENDER_BUFFER, BOX_RENDER_DESTROY, s->buffer, 0);
        }

        if (s->cubes) {
            box_render_packet_resource(p, BOX_RENDER_REFLECTION, BOX_RENDER_DESTROY,
                s->buffer, 0);
            s->cubes = 0;
        }

        box_render_handles_release(handles, s->buffer);
        s->buffer = 0;
        s->capacity = 0;
        s->base.sent = false;
    }
}

/** Add a probe to a scene, without a slot.
 *
 * @param s The scene
 * @param entity Entity of the probe, 0 for the scene probe
 * @return The probe, valid until the next probe is added
 */
static box_reflect_probe_t* box_reflect_add_probe(
    box_reflect_scene_t *s,
    ecs_entity_t entity)
{
    int32_t index = ecs_vec_count(&s->probes);
    box_reflect_probe_t *result = ecs_vec_append_t(NULL, &s->probes, box_reflect_probe_t);
    ecs_os_memset_t(result, 0, box_reflect_probe_t);
    result->entity = entity;
    result->slot = -1;
    if (!entity) {
        s->scene_index = index;
    }

    return result;
}

/** Find the probe of an entity in a scene at the place its record names, searching the scene
 * when the record names another place, and add it when the scene lacks it.
 *
 * @param world The world or a stage, receives the record of an entity that lacks one
 * @param s The scene
 * @param entity Entity with the ReflectionProbe
 * @param record The record of the entity, NULL when it got ReflectionProbe before the module
 * @return The probe, valid until the next probe is added
 */
static box_reflect_probe_t* box_reflect_ensure_probe(
    ecs_world_t *world,
    box_reflect_scene_t *s,
    ecs_entity_t entity,
    RenderReflectProbe *record)
{
    int32_t i, count = ecs_vec_count(&s->probes);
    box_reflect_probe_t *probes = ecs_vec_first(&s->probes);
    box_reflect_probe_t *result = NULL;
    if (record && record->scene == s->base.scene && record->index < count &&
        probes[record->index].entity == entity)
    {
        result = &probes[record->index];
        goto done;
    }

    for (i = 0; i < count && probes[i].entity != entity; i ++) { }
    result = i < count ? &probes[i] : box_reflect_add_probe(s, entity);
    if (record) {
        record->scene = s->base.scene;
        record->index = i;
    } else {
        ecs_set(world, entity, RenderReflectProbe, { s->base.scene, i });
    }

done:
    return result;
}

/** Free the slot of a probe when it has one, forgetting its capture, and for the scene probe
 * the previous capture too.
 *
 * @param s The scene
 * @param probe The probe
 */
static void box_reflect_evict(
    box_reflect_scene_t *s,
    box_reflect_probe_t *probe)
{
    if (!probe->entity) {
        box_reflect_drop_previous(s);
    }

    if (probe->slot >= 0) {
        *ecs_vec_get_t(&s->slots, uint8_t, probe->slot) = 0;
        probe->slot = -1;
        s->resident --;
    }

    probe->captured = false;
    probe->queued = false;
    probe->packet = 0;
}

/** Queue a probe for a new capture when it has a capture or one in flight; a probe without
 * either waits for its first capture already.
 *
 * @param probe The probe
 */
static void box_reflect_queue(
    box_reflect_probe_t *probe)
{
    probe->queued |= probe->captured || probe->packet;
}

/** Queue every probe of a scene for a new capture.
 *
 * @param s The scene
 */
static void box_reflect_queue_all(
    box_reflect_scene_t *s)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&s->probes); i ++) {
        box_reflect_queue(ecs_vec_get_t(&s->probes, box_reflect_probe_t, i));
    }
}

/** Check whether a probe has a capture of what it shows now: reported, with no change since.
 *
 * @param probe The probe
 * @return Whether the capture is current
 */
static bool box_reflect_current(
    const box_reflect_probe_t *probe)
{
    return probe->captured && !probe->queued && !probe->packet;
}

/** Check whether a probe waits for a capture that is not in a packet yet.
 *
 * @param probe The probe
 * @return Whether its next capture can be scheduled
 */
static bool box_reflect_waiting(
    const box_reflect_probe_t *probe)
{
    return !probe->packet && (!probe->captured || probe->queued);
}

/** Check whether the data of a probe captures something else than before: its boxes or its
 * capture point moved or resized. Blend and priority only change how it is blended.
 *
 * @param a The data before
 * @param b The data now
 * @return Whether the probe needs a new capture
 */
static bool box_reflect_moved(
    const box_render_reflection_probe_t *a,
    const box_render_reflection_probe_t *b)
{
    return ecs_os_memcmp(a->center, b->center, ECS_SIZEOF(a->center)) ||
        ecs_os_memcmp(a->axes, b->axes, ECS_SIZEOF(a->axes)) ||
        ecs_os_memcmp(a->extent, b->extent, ECS_SIZEOF(a->extent)) ||
        ecs_os_memcmp(a->projection, b->projection, ECS_SIZEOF(a->projection)) ||
        ecs_os_memcmp(a->capture, b->capture, ECS_SIZEOF(a->capture));
}

/** Check whether a box padded by the half size of another box, then by a radius, reaches the
 * center of that box along the axes of a probe: the boxes of a probe padded by the bounds of a
 * shape, or by the range of a light.
 *
 * @param d The data of the probe
 * @param extent Half size of the box of the probe on its axes
 * @param center World center of the other box
 * @param half World half size of the other box
 * @param radius Distance the padded box reaches beyond itself
 * @return Whether the center is reached
 */
static bool box_reflect_box_reaches(
    const box_render_reflection_probe_t *d,
    const float *extent,
    const vec3 center,
    const vec3 half,
    float radius)
{
    vec3 delta;
    float outside = 0.0f;
    int32_t i;
    glm_vec3_sub(ECS_CONST_CAST(float*, center), ECS_CONST_CAST(float*, d->center), delta);
    for (i = 0; i < 3; i ++) {
        const float *axis = d->axes[i];
        float along = fabsf(glm_vec3_dot(delta, ECS_CONST_CAST(float*, axis)));
        float reach = fabsf(extent[i]) + fabsf(axis[0]) * half[0] + fabsf(axis[1]) * half[1] +
            fabsf(axis[2]) * half[2];
        float out = glm_max(along - reach, 0.0f);
        outside += out * out;
    }

    return outside <= radius * radius;
}

/** Check whether the influence box or the projection box of a probe, padded by the half size
 * of a box and a radius, reaches the center of that box.
 *
 * @param d The data of the probe
 * @param center World center of the box
 * @param half World half size of the box
 * @param radius Distance beyond the box
 * @return Whether either box of the probe is reached
 */
static bool box_reflect_reaches(
    const box_render_reflection_probe_t *d,
    const vec3 center,
    const vec3 half,
    float radius)
{
    return box_reflect_box_reaches(d, d->extent, center, half, radius) ||
        box_reflect_box_reaches(d, d->projection, center, half, radius);
}

/** Give a probe the lowest free slot when it has none.
 *
 * @param s The scene
 * @param probe The probe
 * @return Whether the probe has a slot
 */
static bool box_reflect_admit(
    box_reflect_scene_t *s,
    box_reflect_probe_t *probe)
{
    int32_t i, count = ecs_vec_count(&s->slots);
    uint8_t *slots = ecs_vec_first(&s->slots);
    for (i = 0; probe->slot < 0 && i < count; i ++) {
        if (!slots[i]) {
            slots[i] = 1;
            probe->slot = i;
            s->resident ++;
        }
    }

    return probe->slot >= 0;
}

/** Remove the probes of a scene that the extract did not see, freeing their slots; the probes
 * that remain keep theirs, and the record of a probe that moves to another index follows it.
 *
 * @param world The world
 * @param r The state
 * @param s The scene
 */
static void box_reflect_prune(
    ecs_world_t *world,
    const box_render_reflect_t *r,
    box_reflect_scene_t *s)
{
    int32_t i;
    for (i = ecs_vec_count(&s->probes) - 1; i >= 0; i --) {
        box_reflect_probe_t *probe = ecs_vec_get_t(&s->probes, box_reflect_probe_t, i);
        int32_t last = ecs_vec_count(&s->probes) - 1;
        if (probe->stamp == r->stamp) {
            continue;
        }

        box_reflect_evict(s, probe);
        if (!probe->entity) {
            s->scene_index = -1;
        }

        if (i != last) {
            *probe = *ecs_vec_get_t(&s->probes, box_reflect_probe_t, last);
            RenderReflectProbe *record = probe->entity
                ? ecs_get_mut(world, probe->entity, RenderReflectProbe)
                : NULL;
            if (!probe->entity) {
                s->scene_index = i;
            } else if (record && record->scene == s->base.scene && record->index == last) {
                record->index = i;
            }
        }

        ecs_vec_remove_last(&s->probes);
    }
}

/** Get a point relative to the origin of the world relative to the render origin.
 *
 * @param r The state
 * @param point The point relative to the origin of the world
 * @param out Receives the point relative to the render origin
 */
static void box_reflect_relative(
    const box_render_reflect_t *r,
    const float *point,
    float *out)
{
    int32_t i;
    for (i = 0; i < 3; i ++) {
        out[i] = (float)((double)point[i] - r->origin[i]);
    }
}

/** Fill the data of a probe from the world transform of its entity, ignoring its scale,
 * relative to the origin of the world.
 *
 * @param out Receives the data, all but the slot
 * @param probe The ReflectionProbe
 * @param transform World transform of the entity
 */
static void box_reflect_place(
    box_render_reflection_probe_t *out,
    const ReflectionProbe *probe,
    const WorldTransform *transform)
{
    mat4 m;
    int32_t i, k;
    box_transform_mat4(transform, NULL, m);

    ecs_os_memset_t(out, 0, box_render_reflection_probe_t);
    glm_vec3_copy(m[3], out->center);
    glm_vec3_copy(m[3], out->capture);
    for (i = 0; i < 3; i ++) {
        float length = glm_vec3_norm(m[i]);
        for (k = 0; k < 3; k ++) {
            out->axes[i][k] = length > 0 && isfinite(length)
                ? m[i][k] / length
                : (float)(i == k);
        }

        for (k = 0; k < 3; k ++) {
            out->capture[k] += out->axes[i][k] * probe->offset[i];
        }
    }

    glm_vec3_copy(ECS_CONST_CAST(float*, probe->extent), out->extent);
    glm_vec3_copy(ECS_CONST_CAST(float*, probe->projection), out->projection);
    out->blend = probe->blend;
    out->priority = probe->priority;
}

/** Place the scene probe of a scene: horizontally centered on its static bounds at height
 * above their bottom, the origin of the bounds without static shapes.
 *
 * @param world The world
 * @param s The scene
 * @param height ReflectionBake.scene_probe_height
 */
static void box_reflect_place_scene(
    const ecs_world_t *world,
    box_reflect_scene_t *s,
    float height)
{
    vec3 min = {0, 0, 0}, max = {0, 0, 0};
    box_spatial_static_bounds(world, s->base.scene, min, max);
    s->scene_capture[0] = (min[0] + max[0]) * 0.5f;
    s->scene_capture[1] = min[1] + height;
    s->scene_capture[2] = (min[2] + max[2]) * 0.5f;
    s->height = height;
    s->placed = true;
}

/** Fill the GPU data of the scene probe: no box projection, an influence covering the whole
 * scene and the lowest priority.
 *
 * @param s The scene
 * @param out Receives the data, all but the slot
 */
static void box_reflect_scene_data(
    const box_reflect_scene_t *s,
    box_render_reflection_probe_t *out)
{
    int32_t i;
    ecs_os_memset_t(out, 0, box_render_reflection_probe_t);
    glm_vec3_copy(ECS_CONST_CAST(float*, s->scene_capture), out->center);
    glm_vec3_copy(ECS_CONST_CAST(float*, s->scene_capture), out->capture);
    for (i = 0; i < 3; i ++) {
        out->axes[i][i] = 1.0f;
        out->extent[i] = BOX_REFLECT_SCENE_EXTENT;
    }

    out->priority = INT32_MIN;
    out->scene = 1;
}

/** Order probes for the slots: the scene probe first, then higher priority, then nearer to
 * the cameras of the scene.
 *
 * @param a The first rank
 * @param b The second rank
 * @return Negative when a comes first
 */
static int box_reflect_slot_cmp(
    const void *a,
    const void *b)
{
    const box_reflect_rank_t *ra = a, *rb = b;
    int result = (rb->scene > ra->scene) - (rb->scene < ra->scene);
    if (!result) {
        result = (rb->priority > ra->priority) - (rb->priority < ra->priority);
    }

    if (!result) {
        result = (ra->distance > rb->distance) - (ra->distance < rb->distance);
    }

    return result ? result : (ra->entity > rb->entity) - (ra->entity < rb->entity);
}

/** Order probes for blending: higher priority first, then the smaller influence box, the
 * scene probe last.
 *
 * @param a The first rank
 * @param b The second rank
 * @return Negative when a comes first
 */
static int box_reflect_blend_cmp(
    const void *a,
    const void *b)
{
    const box_reflect_rank_t *ra = a, *rb = b;
    int result = (ra->scene > rb->scene) - (ra->scene < rb->scene);
    if (!result) {
        result = (rb->priority > ra->priority) - (rb->priority < ra->priority);
    }

    if (!result) {
        result = (ra->volume > rb->volume) - (ra->volume < rb->volume);
    }

    return result ? result : (ra->entity > rb->entity) - (ra->entity < rb->entity);
}

/** Rank the probes of a scene, the squared distance to the nearest camera included.
 *
 * @param r The state, receives the ranks
 * @param s The scene
 * @param resident Rank only the resident probes
 * @return The ranks, one per ranked probe
 */
static box_reflect_rank_t* box_reflect_rank(
    box_render_reflect_t *r,
    const box_reflect_scene_t *s,
    bool resident)
{
    int32_t i, c, count = ecs_vec_count(&s->probes), cams = ecs_vec_count(&s->base.cameras);
    const box_reflect_probe_t *probes = ecs_vec_first(&s->probes);
    ecs_vec_clear(&r->ranks);
    for (i = 0; i < count; i ++) {
        if (resident && probes[i].slot < 0) {
            continue;
        }

        box_reflect_rank_t *rank = ecs_vec_append_t(NULL, &r->ranks, box_reflect_rank_t);
        rank->index = i;
        rank->priority = probes[i].data.priority;
        rank->scene = !probes[i].entity;
        rank->entity = probes[i].entity;
        rank->volume = fabsf(probes[i].data.extent[0] * probes[i].data.extent[1] *
            probes[i].data.extent[2]);
        rank->distance = FLT_MAX;
        for (c = 0; c < cams; c ++) {
            float d = glm_vec3_distance2(ECS_CONST_CAST(float*, probes[i].data.center),
                *ecs_vec_get_t(&s->base.cameras, vec3, c));
            rank->distance = glm_min(rank->distance, d);
        }
    }

    return ecs_vec_first(&r->ranks);
}

/** Give slots to the probes of a scene up to the capacity, in the order of
 * box_reflect_slot_cmp. A probe that stays resident keeps its slot.
 *
 * @param r The state
 * @param s The scene
 * @param capacity Slots of the scene
 */
static void box_reflect_assign(
    box_render_reflect_t *r,
    box_reflect_scene_t *s,
    int32_t capacity)
{
    int32_t i, count = ecs_vec_count(&s->probes), old = ecs_vec_count(&s->slots);
    box_reflect_probe_t *probes = ecs_vec_first(&s->probes);
    if (capacity != old) {
        if (s->previous >= capacity) {
            box_reflect_drop_previous(s);
        }

        for (i = 0; i < count; i ++) {
            if (probes[i].slot >= capacity) {
                box_reflect_evict(s, &probes[i]);
            }
        }

        ecs_vec_set_count_t(NULL, &s->slots, uint8_t, capacity);
        for (i = old; i < capacity; i ++) {
            *ecs_vec_get_t(&s->slots, uint8_t, i) = 0;
        }
    }

    if (count <= capacity) {
        for (i = 0; i < count; i ++) {
            box_reflect_admit(s, &probes[i]);
        }

        goto done;
    }

    box_reflect_rank_t *ranks = box_reflect_rank(r, s, false);
    qsort(ranks, (size_t)count, sizeof(box_reflect_rank_t), box_reflect_slot_cmp);
    for (i = capacity; i < count; i ++) {
        box_reflect_evict(s, &probes[ranks[i].index]);
    }

    for (i = 0; i < capacity; i ++) {
        box_reflect_admit(s, &probes[ranks[i].index]);
    }

done:
    return;
}

/** Collect the resident probes of a scene in blend order, after their captures of this frame
 * are scheduled: a probe is ready once its capture was reported or is in flight, since the
 * captures of a packet run before its targets and a packet renders after the earlier ones.
 *
 * @param r The state
 * @param s The scene, receives the list
 */
static void box_reflect_list(
    box_render_reflect_t *r,
    box_reflect_scene_t *s)
{
    const box_reflect_probe_t *probes = ecs_vec_first(&s->probes);
    box_reflect_rank_t *ranks = box_reflect_rank(r, s, true);
    int32_t i, count = ecs_vec_count(&r->ranks);
    qsort(ranks, (size_t)count, sizeof(box_reflect_rank_t), box_reflect_blend_cmp);
    ecs_vec_set_count_t(NULL, &s->list, box_render_reflection_probe_t, count);
    for (i = 0; i < count; i ++) {
        box_render_reflection_probe_t *out = ecs_vec_get_t(
            &s->list, box_render_reflection_probe_t, i);
        const box_reflect_probe_t *probe = &probes[ranks[i].index];
        *out = probe->data;
        out->axes[0][3] = probe->placed ? 0.0f : (float)(probe->sector + 1);
        box_reflect_relative(r, probe->data.center, out->center);
        box_reflect_relative(r, probe->data.capture, out->capture);
        out->slot = (uint32_t)probe->slot;
        out->ready = probe->captured || probe->packet;
        if (!probe->entity && s->previous >= 0 && !out->ready) {
            out->slot = (uint32_t)s->previous;
            out->ready = 1;
        } else if (!probe->entity && s->previous >= 0) {
            out->previous = (uint32_t)s->previous;
            out->fade = s->fade;
        }
    }
}

/** Upload the resident probes of a scene when the backend lacks them or they changed,
 * creating a larger buffer when they do not fit.
 *
 * @param r The state
 * @param p The packet
 * @param s The scene
 */
static void box_reflect_send(
    box_render_reflect_t *r,
    box_render_packet_t *p,
    box_reflect_scene_t *s)
{
    int32_t count = ecs_vec_count(&s->list);
    uint32_t size = (uint32_t)count * (uint32_t)sizeof(box_render_reflection_probe_t);
    if (!count) {
        goto done;
    }

    box_reflect_handle(r, s);
    if (!s->capacity || (uint32_t)count > s->capacity) {
        s->capacity = BOX_REFLECT_MIN_CAPACITY;
        while (s->capacity < (uint32_t)count) {
            s->capacity *= 2;
        }

        box_render_buffer_desc_t *desc = box_render_packet_resource(p, BOX_RENDER_BUFFER,
            BOX_RENDER_CREATE, s->buffer, sizeof(box_render_buffer_desc_t));
        desc->size = s->capacity * (uint64_t)sizeof(box_render_reflection_probe_t);
        desc->usage = BOX_RENDER_BUFFER_STORAGE;
        s->base.sent = false;
    }

    if (s->base.sent && count == ecs_vec_count(&s->sent_list) &&
        !ecs_os_memcmp(ecs_vec_first(&s->list), ecs_vec_first(&s->sent_list), (ecs_size_t)size))
    {
        goto done;
    }

    ecs_os_memcpy(box_render_packet_upload(p, s->buffer, 0, size), ecs_vec_first(&s->list),
        (ecs_size_t)size);
    ecs_vec_set_count_t(NULL, &s->sent_list, box_render_reflection_probe_t, count);
    ecs_os_memcpy(ecs_vec_first(&s->sent_list), ecs_vec_first(&s->list), (ecs_size_t)size);
    s->base.sent = true;
done:
    return;
}

/** Write the probe counts of a scene into the ReflectionBakeStatus of its entity when they
 * changed.
 *
 * @param it The iterator of the system
 * @param s The scene
 */
static void box_reflect_status(
    ecs_iter_t *it,
    const box_reflect_scene_t *s)
{
    const ReflectionBakeStatus *status = box_probe_scene_status(it->world, &s->base,
        ecs_id(ReflectionBakeStatus));
    int32_t probes = ecs_vec_count(&s->probes), captured = s->captured;
    bool converged = !s->base.error && captured == s->resident;
    if (!status) {
        goto done;
    }

    bool same_error = box_probe_scene_error_same(&s->base, status->error);
    if (status->probes != probes || status->resident != s->resident ||
        status->captured != captured || status->converged != converged || !same_error ||
        status->captures != s->captures)
    {
        ReflectionBakeStatus value = *status;
        value.captures = s->captures;
        value.probes = probes;
        value.resident = s->resident;
        value.captured = captured;
        value.converged = converged;
        value.error = ECS_CONST_CAST(char*, s->base.error);
        ecs_set_ptr(it->stage, s->base.entity, ReflectionBakeStatus, &value);
    }

done:
    return;
}

/** Take the ReflectionBake of every scene, adding entries for new scenes and removing those
 * of scenes that lost it.
 *
 * @param world The world
 * @param r The state
 * @param p The packet
 */
static void box_reflect_bakes(
    ecs_world_t *world,
    box_render_reflect_t *r,
    box_render_packet_t *p)
{
    int32_t i;
    for (i = 0; i < box_probe_scenes_count(&r->scenes); i ++) {
        box_reflect_scene_t *s = box_probe_scenes_get(&r->scenes, i);
        box_dvec3_copy(r->origin, s->origin);
        s->volume = 0;
        s->volume_buffer = 0;
        s->sector_volume = 0;
        s->sector_volume_buffer = 0;
    }

    ecs_iter_t qit = ecs_query_iter(world, r->bakes);
    while (ecs_query_next(&qit)) {
        const ReflectionBake *bakes = ecs_field(&qit, ReflectionBake, 0);
        int32_t row;
        for (row = 0; row < qit.count; row ++) {
            const ReflectionBake *bake = &bakes[row];
            box_reflect_scene_t *s = box_probe_scenes_take(&r->scenes,
                box_view_scene_field(&qit, 1, row), qit.entities[row]);
            if (!s) {
                continue;
            }

            s->base.error = bake->resolution < BOX_REFLECT_RESOLUTION_MIN ||
                bake->resolution > BOX_REFLECT_RESOLUTION_MAX
                ? BOX_REFLECT_RESOLUTION_ERROR
                : NULL;
            s->resolution = bake->resolution;
            s->base.budget_ms = bake->budget_ms;
            s->threshold.light = bake->light_threshold;
            s->threshold.color = bake->color_threshold;
            box_probe_scene_environment(world, &s->base, bake->environment);
            uint64_t revision = box_spatial_static_revision(world, s->base.scene);
            bool changed = !s->bounded || revision != s->revision;
            s->revision = revision;
            if (changed) {
                glm_vec3_zero(s->min);
                glm_vec3_zero(s->max);
                box_spatial_static_bounds(world, s->base.scene, s->min, s->max);
                s->bounded = true;
            }

            s->follow_radius = bake->follow_radius;
            s->follow_blend = bake->follow_blend;
            s->follow = false;
            if (!bake->scene_probe) {
                s->anchored = false;
                continue;
            }

            vec3 focus;
            if (bake->follow_focus && box_reflect_focus(world, s->base.scene, focus)) {
                s->follow = true;
                box_reflect_place_focus(s, focus, bake->scene_probe_height,
                    bake->follow_distance);
            } else if (changed || !s->placed || s->anchored ||
                s->height != bake->scene_probe_height)
            {
                box_reflect_place_scene(world, s, bake->scene_probe_height);
                s->anchored = false;
            }

            box_reflect_probe_t *probe = s->scene_index >= 0
                ? ecs_vec_get_t(&s->probes, box_reflect_probe_t, s->scene_index)
                : box_reflect_add_probe(s, 0);
            box_render_reflection_probe_t was = probe->data;
            box_reflect_scene_data(s, &probe->data);
            if (box_reflect_moved(&was, &probe->data) &&
                !(s->follow && box_reflect_hold(s, probe)))
            {
                box_reflect_queue(probe);
            }

            probe->stamp = r->stamp;
        }
    }

    box_probe_scenes_sweep(&r->scenes, p);
}

/** Take the place of a probe in the frame of the mover that carries it, when one does, queueing
 * it when it moved or resized there.
 *
 * @param world The world
 * @param probe The probe
 * @param value Its ReflectionProbe
 * @return Whether a mover carries it
 */
static bool box_reflect_carried(
    const ecs_world_t *world,
    box_reflect_probe_t *probe,
    const ReflectionProbe *value)
{
    WorldTransform local;
    box_render_reflection_probe_t was = probe->local;
    ecs_entity_t mover = box_sector_mover_of(world, probe->entity);
    mat4 relative;
    bool result = mover && box_bake_relative(world, probe->entity, mover, relative);
    if (result) {
        box_transform_from_mat4(relative, NULL, &local);
        box_reflect_place(&probe->local, value, &local);
        if (mover != probe->mover || box_reflect_moved(&was, &probe->local)) {
            box_reflect_queue(probe);
        }
    } else if (probe->mover) {
        box_reflect_queue(probe);
    }

    probe->mover = result ? mover : 0;

    return result;
}

/** Take the ReflectionProbe of every entity in a scene with ReflectionBake, queueing the
 * probes that moved or resized.
 *
 * @param world The world
 * @param stage The stage of the extract, receives the records of entities that lack one
 * @param r The state
 */
static void box_reflect_probes(
    ecs_world_t *world,
    ecs_world_t *stage,
    box_render_reflect_t *r)
{
    ecs_iter_t qit = ecs_query_iter(world, r->probes);
    while (ecs_query_next(&qit)) {
        const ReflectionProbe *probes = ecs_field(&qit, ReflectionProbe, 0);
        const WorldTransform *transforms = ecs_field(&qit, WorldTransform, 1);
        RenderReflectProbe *records = ecs_field(&qit, RenderReflectProbe, 3);
        bool spread = box_transform_spread(world, qit.table);
        int32_t row;
        for (row = 0; row < qit.count; row ++) {
            box_reflect_scene_t *s = box_reflect_find(r, box_view_scene_field(&qit, 2, row));
            if (!s) {
                continue;
            }

            box_reflect_probe_t *probe = box_reflect_ensure_probe(stage, s, qit.entities[row],
                records ? &records[row] : NULL);
            box_render_reflection_probe_t was = probe->data;
            WorldTransform buf;
            const WorldTransform *t = spread
                ? box_transform_spread_world(world, qit.entities[row], &buf)
                : &transforms[row];
            box_reflect_place(&probe->data, &probes[row], t);
            if (box_reflect_carried(world, probe, &probes[row])) {
                probe->data.local = 1;
            } else if (box_reflect_moved(&was, &probe->data)) {
                box_reflect_queue(probe);
            }

            probe->stamp = r->stamp;
        }
    }
}

/** Find the sector every probe of a scene is in, queueing the probes whose captures show others
 * than before.
 *
 * The scene probe is outdoors wherever it stands, as it lights every sector without another. A
 * probe lights the sectors in the place of the outdoors only when it shows exactly that place.
 *
 * @param world The world
 * @param p The packet
 * @param s The scene
 */
static void box_reflect_sectors(
    ecs_world_t *world,
    box_render_packet_t *p,
    box_reflect_scene_t *s)
{
    int32_t i, first = ecs_vec_count(&p->sunlit);
    box_render_place_t outdoors, place;
    box_render_place(world, p, s->base.scene, 0, &outdoors);
    for (i = 0; i < ecs_vec_count(&s->probes); i ++) {
        box_reflect_probe_t *probe = ecs_vec_get_t(&s->probes, box_reflect_probe_t, i);
        int32_t was = probe->sector;
        probe->sector = box_render_place_sector(world, s->base.scene, probe->entity,
            probe->data.capture);
        probe->sector = probe->entity ? probe->sector : glm_imin(probe->sector, 0);
        box_render_place(world, p, s->base.scene, probe->sector, &place);
        ecs_vec_set_count_t(NULL, &p->sunlit, bool, first);
        probe->placed = probe->sector < 0 || place.key == outdoors.key;
        if (place.key != probe->place || (place.key && probe->sector != was)) {
            box_reflect_queue(probe);
        }

        probe->place = place.key;
    }
}

/** Collect the cameras of the views of every scene, the lights of the first one and the probe
 * volume buffer they show.
 *
 * @param r The state
 * @param p The packet
 */
static void box_reflect_cameras(
    box_render_reflect_t *r,
    box_render_packet_t *p)
{
    int32_t i, count = ecs_vec_count(&p->views);
    box_probe_scenes_views(&r->scenes, p);
    for (i = 0; i < count; i ++) {
        const box_render_view_t *rv = ecs_vec_get_t(&p->views, box_render_view_t, i);
        box_reflect_scene_t *s = box_reflect_find(r, rv->scene);
        if (s && !s->volume && rv->volume) {
            s->volume = rv->volume;
            s->volume_buffer = rv->volume_buffer;
        }

        if (s && !s->sector_volume && rv->sector_volume) {
            s->sector_volume = rv->sector_volume;
            s->sector_volume_buffer = rv->sector_volume_buffer;
        }
    }
}

/** Point the lit views that sample reflections at the reflection probe buffer of their scene.
 *
 * @param r The state
 * @param p The packet
 */
static void box_reflect_views(
    const box_render_reflect_t *r,
    box_render_packet_t *p)
{
    int32_t i, count = ecs_vec_count(&p->views);
    for (i = 0; i < count; i ++) {
        box_render_view_t *rv = ecs_vec_get_t(&p->views, box_render_view_t, i);
        const box_reflect_scene_t *s = box_reflect_find(r, rv->scene);
        if (s && s->base.sent && ecs_vec_count(&s->list) && rv->lights.enabled &&
            (rv->features & BOX_RENDER_FEATURE_REFLECTIONS))
        {
            const box_render_reflection_probe_t *last = ecs_vec_last_t(
                &s->list, box_render_reflection_probe_t);
            rv->reflections = s->buffer;
            rv->reflection_count = (uint32_t)ecs_vec_count(&s->list);
            rv->reflection_listed = rv->reflection_count - last->scene;
        }
    }
}

/** Get the cubemap slots a scene has on the backend of a world.
 *
 * @param world The world
 * @return maxTextureArrayLayers of the device divided by the faces of a cubemap
 */
static int32_t box_reflect_capacity(
    ecs_world_t *world)
{
    box_render_gpu_device_t device;
    int32_t layers = BOX_RENDER_REFLECT_LAYERS;
    if (box_render_gpu_device(world, &device) && device.ready && device.texture_layers > 0) {
        layers = device.texture_layers;
    }

    return layers / BOX_REFLECT_FACES;
}

/** Forget the captures of every probe of a scene, those in flight included.
 *
 * @param s The scene
 */
static void box_reflect_uncapture(
    box_reflect_scene_t *s)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&s->probes); i ++) {
        box_reflect_probe_t *probe = ecs_vec_get_t(&s->probes, box_reflect_probe_t, i);
        probe->captured = false;
        probe->queued = false;
        probe->packet = 0;
    }

    box_reflect_drop_previous(s);
    s->base.relit = false;
    s->base.settled = false;
}

/** Make the cubemap array of a scene hold the slots in use at its resolution: a power of two
 * of at least BOX_REFLECT_MIN_CAPACITY slots above the highest one a probe has, none without
 * resident probes or with an error. A new array keeps the captures at the same resolution.
 *
 * @param r The state
 * @param p The packet
 * @param s The scene, with its slots assigned
 * @param capacity Slots of the scene
 */
static void box_reflect_texture(
    box_render_reflect_t *r,
    box_render_packet_t *p,
    box_reflect_scene_t *s,
    int32_t capacity)
{
    int32_t i, used = 0;
    uint32_t cubes = 0;
    for (i = 0; i < ecs_vec_count(&s->probes); i ++) {
        used = glm_max(used, ecs_vec_get_t(&s->probes, box_reflect_probe_t, i)->slot + 1);
    }

    used = used ? glm_max(used, s->previous + 1) : 0;

    if (used && !s->base.error) {
        cubes = BOX_REFLECT_MIN_CAPACITY;
        while (cubes < (uint32_t)used) {
            cubes *= 2;
        }

        cubes = glm_min(cubes, (uint32_t)capacity);
    }

    if (cubes == s->cubes && (!cubes || s->made == s->resolution)) {
        goto done;
    }

    if (!cubes || s->made != s->resolution) {
        box_reflect_uncapture(s);
    }

    if (!cubes) {
        box_render_packet_resource(p, BOX_RENDER_REFLECTION, BOX_RENDER_DESTROY, s->buffer, 0);
        s->cubes = 0;
        goto done;
    }

    box_reflect_handle(r, s);
    box_render_reflection_desc_t *desc = box_render_packet_resource(p, BOX_RENDER_REFLECTION,
        BOX_RENDER_CREATE, s->buffer, sizeof(box_render_reflection_desc_t));
    desc->resolution = (uint32_t)s->resolution;
    desc->cubes = cubes;
    s->cubes = cubes;
    s->made = s->resolution;
done:
    return;
}

/** Find the probe of a scene in flight with a capture into a slot.
 *
 * @param s The scene
 * @param slot The slot
 * @param ticket Ticket of the capture
 * @return The probe, NULL when no probe waits for that capture
 */
static box_reflect_probe_t* box_reflect_flight(
    box_reflect_scene_t *s,
    uint32_t slot,
    uint32_t ticket)
{
    box_reflect_probe_t *result = NULL;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&s->probes); i ++) {
        box_reflect_probe_t *probe = ecs_vec_get_t(&s->probes, box_reflect_probe_t, i);
        if (probe->packet && probe->ticket == ticket && probe->slot == (int32_t)slot) {
            result = probe;
            break;
        }
    }

    return result;
}

/** Mark the probes the backend reported captured.
 *
 * @param world The world
 * @param r The state
 */
static void box_reflect_captured(
    ecs_world_t *world,
    box_render_reflect_t *r)
{
    int32_t i, j;
    ecs_vec_t *results = &r->scenes.results;
    box_render_gpu_reflect_captured(world, results);
    for (i = 0; i < ecs_vec_count(results); i ++) {
        const box_render_bake_result_t *res = ecs_vec_get_t(
            results, box_render_bake_result_t, i);
        for (j = 0; j < box_probe_scenes_count(&r->scenes); j ++) {
            box_reflect_scene_t *s = box_probe_scenes_get(&r->scenes, j);
            box_reflect_probe_t *probe = s->buffer == res->volume && s->cubes
                ? box_reflect_flight(s, res->probe, res->generation)
                : NULL;
            if (probe) {
                probe->captured = true;
                probe->packet = 0;
                s->captures ++;
                break;
            }
        }
    }
}

/** Queue the probes of a scene again whose packet the backend released without reporting
 * their capture, and count the probes whose capture is current.
 *
 * @param s The scene
 * @param rendered Packets the backend released, as RenderStatus.rendered
 */
static void box_reflect_requeue(
    box_reflect_scene_t *s,
    int32_t rendered)
{
    int32_t i;
    s->captured = 0;
    s->landed = 0;
    for (i = 0; i < ecs_vec_count(&s->probes); i ++) {
        box_reflect_probe_t *probe = ecs_vec_get_t(&s->probes, box_reflect_probe_t, i);
        if (probe->packet && probe->packet <= rendered) {
            probe->packet = 0;
            probe->queued |= probe->captured;
        }

        s->captured += probe->slot >= 0 && box_reflect_current(probe);
        s->landed += probe->slot >= 0 && probe->captured;
    }
}

/** Queue the probes of a scene that a light reaches: within its range, or every probe for a
 * directional light or a change of the whole scene. A light reaches a scene probe that follows
 * the focus within the follow radius of it.
 *
 * @param ctx The scene
 * @param l The light, NULL for the whole scene
 */
static void box_reflect_mark_light(
    void *ctx,
    const box_render_light_t *l)
{
    box_reflect_scene_t *s = ctx;
    vec3 zero = {0, 0, 0}, at = {0, 0, 0};
    int32_t i;
    for (i = 0; l && i < 3; i ++) {
        at[i] = (float)((double)l->position[i] + s->origin[i]);
    }

    for (i = 0; i < ecs_vec_count(&s->probes); i ++) {
        box_reflect_probe_t *probe = ecs_vec_get_t(&s->probes, box_reflect_probe_t, i);
        bool reaches = !probe->entity && s->follow
            ? box_reflect_within(probe->data.capture, at, zero,
                l ? s->follow_radius + l->range : 0.0f)
            : box_reflect_reaches(&probe->data, at, zero, l ? l->range : 0.0f);
        if (probe->mover && l) {
            continue;
        }

        if (!l || !(l->range > 0) || reaches) {
            box_reflect_queue(probe);
        }
    }

    if (!l || !(l->range > 0)) {
        s->base.relit = true;
    }
}

/** Queue the probes of a scene that changed what they show since the last frame: those the
 * regions of the static shapes that changed reach, those the lights that changed reach and
 * every probe when the light bake of the scene showed a new pass, converged, started or ended.
 *
 * Another source of the environment the captures see queues every probe, and so does a new
 * version of it unless a directional light is held within the thresholds of its captured
 * state, which the source then follows.
 *
 * Content that only moved, such as drifting clouds, is no new version here.
 *
 * @param r The state
 * @param s The scene
 */
static void box_reflect_invalidate(
    box_render_reflect_t *r,
    box_reflect_scene_t *s)
{
    const box_render_bake_t *b = r->bake;
    const box_bake_volume_t *v = b ? box_bake_find(b, s->base.scene) : NULL;
    uint32_t handle = v ? v->handle : 0;
    int32_t i, j, switches = v ? v->switches : 0;
    for (i = 0; b && i < ecs_vec_count(&b->regions); i ++) {
        const box_bake_region_t *region = ecs_vec_get_t(&b->regions, box_bake_region_t, i);
        vec3 center, half;
        if (region->scene != s->base.scene) {
            continue;
        }

        glm_vec3_center(ECS_CONST_CAST(float*, region->min), ECS_CONST_CAST(float*, region->max),
            center);
        glm_vec3_sub(ECS_CONST_CAST(float*, region->max), center, half);
        for (j = 0; j < ecs_vec_count(&s->probes); j ++) {
            box_reflect_probe_t *probe = ecs_vec_get_t(&s->probes, box_reflect_probe_t, j);
            bool reaches = !probe->entity && s->follow
                ? box_reflect_within(probe->data.capture, center, half, s->follow_radius)
                : box_reflect_reaches(&probe->data, center, half, 0.0f);
            if (reaches && !probe->mover) {
                box_reflect_queue(probe);
            }
        }
    }

    if (s->base.viewed) {
        box_bake_light_set_t lights;
        box_bake_view_lights(r->lights_state, s->base.scene, &lights);
        box_bake_lights_compare(&r->light_map, &s->record, &s->base.view, &lights, true,
            &s->threshold, box_reflect_mark_light, s);
    }

    if (s->bake_known && (handle != s->bake_handle || switches != s->bake_switches)) {
        box_reflect_queue_all(s);
        s->base.relit |= s->bake_settled;
    }

    if (s->env_known && (s->base.env_handle != s->env_was_handle ||
        (s->base.env_content != s->env_was_content && !s->record.held)))
    {
        box_reflect_queue_all(s);
        s->base.relit = true;
    }

    s->env_known = true;
    s->env_was_handle = s->base.env_handle;
    s->env_was_content = s->base.env_content;

    s->bake_known = true;
    s->bake_handle = handle;
    s->bake_switches = switches;
    s->bake_settled = !v || v->base.settled || !v->compute;
}

/** Order probes for their captures: the scene probe first, then nearer to the cameras of the
 * scene.
 *
 * @param a The first rank
 * @param b The second rank
 * @return Negative when a comes first
 */
static int box_reflect_capture_cmp(
    const void *a,
    const void *b)
{
    const box_reflect_rank_t *ra = a, *rb = b;
    int result = (rb->scene > ra->scene) - (rb->scene < ra->scene);
    if (!result) {
        result = (ra->distance > rb->distance) - (ra->distance < rb->distance);
    }

    return result ? result : (ra->entity > rb->entity) - (ra->entity < rb->entity);
}

/** Get the entity of a sector of the portal index.
 *
 * @param world The world
 * @param sector Index of the sector, -1 for none
 * @return The entity, 0 for the outdoors and for none
 */
static ecs_entity_t box_reflect_sector_entity(
    ecs_world_t *world,
    int32_t sector)
{
    return sector > 0
        ? ecs_vec_get_t(&box_portal_index(world)->sector->sectors, box_sector_t, sector)->entity
        : 0;
}

/** Add a batch of the captures of the probe of a rank and of those after it that show the same: a
 * mover carries them or not alike, and what their sectors show is the same.
 *
 * Probes a mover carries look along their axes and are lit without the directional lights,
 * which do not move with them, over the sector grid the views sample.
 *
 * @param world The world
 * @param r The state
 * @param p The packet
 * @param s The scene
 * @param ranks The ranks of the probes to capture, in capture order
 * @param first The rank of the first probe, which is not in the packet yet
 * @param count Ranks
 * @param packet Number of the packet, as RenderStatus.submitted after it
 */
static void box_reflect_batch(
    ecs_world_t *world,
    const box_render_reflect_t *r,
    box_render_packet_t *p,
    box_reflect_scene_t *s,
    const box_reflect_rank_t *ranks,
    int32_t first,
    int32_t count,
    int32_t packet)
{
    box_reflect_probe_t *probes = ecs_vec_first(&s->probes);
    const box_reflect_probe_t *lead = &probes[ranks[first].index];
    box_render_reflect_batch_t *batch = NULL;
    bool carried = lead->mover != 0;
    int32_t i, k;
    for (i = first; i < count; i ++) {
        box_reflect_probe_t *probe = &probes[ranks[i].index];
        if ((i != first && probe->packet) || (probe->mover != 0) != carried ||
            probe->place != lead->place || (lead->place && probe->sector != lead->sector))
        {
            continue;
        }

        if (!batch) {
            batch = ecs_vec_append_t(NULL, &p->reflections, box_render_reflect_batch_t);
            ecs_os_memset_t(batch, 0, box_render_reflect_batch_t);
            box_render_packet_use(p, BOX_RENDER_SHADER_BAKE);
            batch->texture = s->buffer;
            batch->ticket = s->ticket;
            batch->scene = s->base.scene;
            batch->size = s->resolution;
            box_render_place(world, p, s->base.scene, lead->sector, &batch->place);
            batch->lights = s->base.view;
            box_bake_place_view_lights(world, r->lights_state, p, s->base.scene,
                box_reflect_sector_entity(world, lead->sector), &batch->place, &batch->lights);
            batch->lights.enabled = true;
            batch->lights.directional = carried ? 0u : batch->lights.directional;
            batch->volume = carried ? s->sector_volume : lead->placed ? s->volume : 0;
            batch->volume_buffer = carried ? s->sector_volume_buffer : s->volume_buffer;
            batch->environment = s->base.env_handle;
            batch->carried = carried;
            for (k = 0; k < 3; k ++) {
                batch->bounds_min[k] = (float)((double)s->min[k] - r->origin[k]);
                batch->bounds_max[k] = (float)((double)s->max[k] - r->origin[k]);
            }

            batch->first = ecs_vec_count(&p->probes);
        }

        box_render_probe_capture_t *out = ecs_vec_append_t(
            NULL, &p->probes, box_render_probe_capture_t);
        ecs_os_memset_t(out, 0, box_render_probe_capture_t);
        box_reflect_relative(r, probe->data.capture, out->position);
        out->index = (uint32_t)probe->slot;
        out->turned = carried;
        for (k = 0; carried && k < 3; k ++) {
            glm_vec3_copy(probe->data.axes[k], out->axes[k]);
        }

        probe->ticket = s->ticket ++;
        probe->packet = packet;
        probe->queued = false;
        batch->count ++;
    }
}

/** Add the captures of the next resident probes of a scene that wait for one to the packet,
 * every one of them in a headless run: a batch of those no mover carries and one of those
 * movers carry, each split by the sectors the probes show.
 *
 * @param world The world
 * @param r The state
 * @param p The packet
 * @param s The scene
 * @param headless Whether the run is headless
 * @param packet Number of the packet, as RenderStatus.submitted after it
 */
static void box_reflect_schedule(
    ecs_world_t *world,
    box_render_reflect_t *r,
    box_render_packet_t *p,
    box_reflect_scene_t *s,
    bool headless,
    int32_t packet)
{
    box_reflect_probe_t *probes = ecs_vec_first(&s->probes);
    box_reflect_rank_t *ranks = box_reflect_rank(r, s, true);
    int32_t i, n = 0, count = ecs_vec_count(&r->ranks);
    for (i = 0; i < count; i ++) {
        if (box_reflect_waiting(&probes[ranks[i].index])) {
            ranks[n ++] = ranks[i];
        }
    }

    count = headless
        ? n
        : glm_min(n, box_probe_scene_budget(&r->scenes, &s->base, BOX_REFLECT_FRAME_MAX));
    if (count) {
        qsort(ranks, (size_t)n, sizeof(box_reflect_rank_t), box_reflect_capture_cmp);
        for (i = 0; i < count; i ++) {
            if (!probes[ranks[i].index].packet) {
                box_reflect_batch(world, r, p, s, ranks, i, count, packet);
            }
        }
    }
}

/** Make the cubemap array of a scene hold its resident probes and capture the next ones.
 *
 * @param world The world
 * @param r The state
 * @param p The packet
 * @param s The scene, with its slots assigned
 * @param capacity Slots of the scene
 * @param gpu Whether the GPU backend renders
 * @param headless Whether the run is headless
 * @param status The render status, NULL before the first packet
 */
static void box_reflect_progress(
    ecs_world_t *world,
    box_render_reflect_t *r,
    box_render_packet_t *p,
    box_reflect_scene_t *s,
    int32_t capacity,
    bool gpu,
    bool headless,
    const RenderStatus *status)
{
    box_reflect_texture(r, p, s, capacity);
    box_reflect_requeue(s, status ? status->rendered : 0);
    bool progress = gpu && s->cubes && !s->base.error && s->base.budget_ms > 0 &&
        s->base.viewed;
    if (progress && s->bake_settled) {
        s->base.settled |= s->captured == s->resident ||
            (s->base.relit && s->landed == s->resident);
    }

    s->base.pending = progress && s->captured < s->resident;
    if (s->base.pending) {
        box_reflect_schedule(world, r, p, s, headless, (status ? status->submitted : 0) + 1);
        r->scenes.pending += s->base.settled ? 0 : s->resident - s->captured;
    }
}

/** Report the captures left of the scenes that progress as BOX_TASK_REFLECTIONS, not
 * blocking: the resident probes and those captured. Once no scene progresses the report shows
 * its total done for one frame and ends.
 *
 * @param world The world
 * @param r The state
 */
static void box_reflect_report(
    ecs_world_t *world,
    box_render_reflect_t *r)
{
    int32_t i, done = 0, total = 0;
    bool busy = false;
    for (i = 0; i < box_probe_scenes_count(&r->scenes); i ++) {
        const box_reflect_scene_t *s = box_probe_scenes_get(&r->scenes, i);
        if (s->base.pending) {
            done += s->captured;
            total += s->resident;
            busy = true;
        }
    }

    box_probe_scenes_report(world, &r->scenes, BOX_TASK_REFLECTIONS, busy, done, total);
}

/** Keep the probes of every scene with ReflectionBake, give them slots, upload them and
 * capture them.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractReflect(
    ecs_iter_t *it)
{
    box_render_reflect_t *r = it->ctx;
    ecs_world_t *world = it->world;
    box_render_packet_t *p = box_render_packet(world);
    const App *app = ecs_singleton_get(world, App);
    const RenderStatus *status = ecs_singleton_get(world, RenderStatus);
    box_render_gpu_device_t device;
    bool gpu = box_render_gpu_device(world, &device) && !device.failed;
    int32_t i, capacity = box_reflect_capacity(world);
    if (box_probe_scenes_begin(&r->scenes, p)) {
        for (i = 0; i < box_probe_scenes_count(&r->scenes); i ++) {
            box_reflect_scene_t *s = box_probe_scenes_get(&r->scenes, i);
            s->capacity = 0;
            s->cubes = 0;
            box_reflect_uncapture(s);
        }
    }

    r->stamp ++;
    if (!r->bake) {
        r->bake = box_bake_state(world);
    }

    if (!r->lights_state) {
        r->lights_state = box_render_lights_state(world);
    }

    box_dvec3_copy(p->origin, r->origin);
    box_reflect_bakes(world, r, p);
    if (r->bake) {
        r->bake->reflecting = box_probe_scenes_count(&r->scenes) != 0;
    }

    box_reflect_probes(world, it->stage, r);
    box_reflect_cameras(r, p);
    box_probe_scenes_timing(&r->scenes, world, box_render_gpu_reflect_timing);
    box_reflect_captured(world, r);
    r->scenes.pending = 0;
    for (i = 0; i < box_probe_scenes_count(&r->scenes); i ++) {
        box_reflect_scene_t *s = box_probe_scenes_get(&r->scenes, i);
        box_reflect_prune(world, r, s);
        box_reflect_sectors(world, p, s);
        box_reflect_assign(r, s, capacity);
        box_reflect_invalidate(r, s);
        box_reflect_progress(world, r, p, s, capacity, gpu, app && app->headless, status);
        box_reflect_fade(s, it->delta_time);
        box_reflect_list(r, s);
        box_reflect_send(r, p, s);
        box_reflect_status(it, s);
    }

    box_reflect_report(world, r);
    box_reflect_views(r, p);
}

/** Free the state of the reflection probe extract.
 *
 * @param ctx The state
 */
static void box_reflect_free(
    void *ctx)
{
    box_render_reflect_t *r = ctx;
    box_probe_scenes_fini(&r->scenes);
    ecs_vec_fini_t(NULL, &r->ranks, box_reflect_rank_t);
    ecs_map_fini(&r->light_map);
    ecs_os_free(r);
}

/** Create a query of a component, the WorldTransform of its entity when asked, the optional
 * Scene of its entity or an ancestor, and the optional record the extract keeps on the entity.
 *
 * @param world The world
 * @param component The component
 * @param transform Whether the WorldTransform comes between them, which the entity needs
 * @param record Private component after the Scene, 0 for none
 * @param name The name of the query entity
 * @return The query
 */
static ecs_query_t* box_reflect_query(
    ecs_world_t *world,
    ecs_entity_t component,
    bool transform,
    ecs_entity_t record,
    const char *name)
{
    ecs_query_desc_t desc = {
        .entity = ecs_entity(world, { .name = name }),
        .terms = {{ .id = component, .inout = EcsIn }},
        .cache_kind = EcsQueryCacheAuto
    };
    int32_t scene = 1;
    if (transform) {
        desc.terms[1] = (ecs_term_t){
            .id = ecs_id(WorldTransform), .inout = EcsIn
        };
        scene = 2;
    }

    desc.terms[scene] = (ecs_term_t){
        .id = ecs_id(Scene),
        .src.id = EcsSelf | EcsUp,
        .trav = EcsChildOf,
        .inout = EcsInOutNone,
        .oper = EcsOptional
    };

    if (record) {
        desc.terms[scene + 1] = (ecs_term_t){
            .id = record, .inout = EcsInOut, .oper = EcsOptional
        };
    }

    return ecs_query_init(world, &desc);
}

void box_render_reflect_init(
    ecs_world_t *world)
{
    box_render_reflect_t *r = ecs_os_calloc_t(box_render_reflect_t);
    box_probe_scenes_init(&r->scenes, &(box_probe_scenes_desc_t){
        .size = ECS_SIZEOF(box_reflect_scene_t),
        .first_handle = BOX_RENDER_BUFFER_REFLECT_FIRST,
        .init = box_reflect_scene_init,
        .fini = box_reflect_scene_fini,
        .release = box_reflect_release
    });
    ecs_vec_init_t(NULL, &r->ranks, box_reflect_rank_t, 0);
    ecs_map_init(&r->light_map, NULL);
    ECS_COMPONENT_DEFINE(world, RenderReflectProbe);
    ecs_add_pair(world, ecs_id(RenderReflectProbe), EcsOnInstantiate, EcsDontInherit);
    box_types_status(world, ecs_id(ReflectionProbe), ecs_id(RenderReflectProbe));
    r->bakes = box_reflect_query(world, ecs_id(ReflectionBake), false, 0, "ReflectionBakes");
    r->probes = box_reflect_query(world, ecs_id(ReflectionProbe), true,
        ecs_id(RenderReflectProbe), "ReflectionProbes");

    ECS_COMPONENT_DEFINE(world, RenderReflect);
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.Reflect" }),
        .phase = RenderExtract,
        .run = BoxRenderExtractReflect,
        .ctx = r
    });
    box_state_hooks(world, RenderReflect, box_reflect_free);
    ecs_singleton_set(world, RenderReflect, { r });
}

/** Get the state of the reflection probe extract of a world.
 *
 * @param world The world
 * @return The state, NULL without the extract
 */
static const box_render_reflect_t* box_reflect_state(
    const ecs_world_t *world)
{
    return box_state(world, RenderReflect);
}

const box_render_reflection_probe_t* box_render_reflect_probes(
    const ecs_world_t *world,
    ecs_entity_t scene,
    int32_t *count)
{
    const box_render_reflect_t *r = box_reflect_state(world);
    const box_reflect_scene_t *s = r ? box_reflect_find(r, scene) : NULL;
    *count = s ? ecs_vec_count(&s->list) : 0;

    return s ? ecs_vec_first(&s->list) : NULL;
}

uint32_t box_render_reflect_texture(
    const ecs_world_t *world,
    ecs_entity_t scene)
{
    const box_render_reflect_t *r = box_reflect_state(world);
    const box_reflect_scene_t *s = r ? box_reflect_find(r, scene) : NULL;

    return s && s->cubes ? s->buffer : 0;
}

int32_t box_render_reflect_pending(
    const ecs_world_t *world)
{
    const box_render_reflect_t *r = box_reflect_state(world);

    return r ? r->scenes.pending : 0;
}

int32_t box_render_reflect_queue(
    const ecs_world_t *world,
    ecs_entity_t scene,
    ecs_entity_t *out,
    int32_t max)
{
    box_render_reflect_t *r = ECS_CONST_CAST(box_render_reflect_t*, box_reflect_state(world));
    const box_reflect_scene_t *s = r ? box_reflect_find(r, scene) : NULL;
    int32_t i, n = 0;
    if (!s) {
        goto done;
    }

    const box_reflect_probe_t *probes = ecs_vec_first(&s->probes);
    box_reflect_rank_t *ranks = box_reflect_rank(r, s, true);
    for (i = 0; i < ecs_vec_count(&r->ranks); i ++) {
        const box_reflect_probe_t *probe = &probes[ranks[i].index];
        if (probe->queued || (!probe->captured && !probe->packet)) {
            ranks[n ++] = ranks[i];
        }
    }

    qsort(ranks, (size_t)n, sizeof(box_reflect_rank_t), box_reflect_capture_cmp);
    for (i = 0; out && i < n && i < max; i ++) {
        out[i] = ranks[i].entity;
    }

done:
    return n;
}

void box_render_reflect_settle(
    ecs_world_t *world,
    ecs_entity_t scene)
{
    box_render_reflect_t *r = ECS_CONST_CAST(box_render_reflect_t*, box_reflect_state(world));
    box_reflect_scene_t *s = r ? box_reflect_find(r, scene) : NULL;
    int32_t i;
    for (i = 0; s && i < ecs_vec_count(&s->probes); i ++) {
        box_reflect_probe_t *probe = ecs_vec_get_t(&s->probes, box_reflect_probe_t, i);
        if (probe->slot >= 0) {
            probe->captured = true;
            probe->queued = false;
            probe->packet = 0;
        }
    }
}
