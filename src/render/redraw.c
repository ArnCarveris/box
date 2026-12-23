/**
 * @file render/redraw.c
 * @brief The targets that redraw on change: in which frames they draw their views.
 *
 * A target with box_render_target_t.on_demand draws when its views, their scenes or the time of
 * moving content in them changed, and while temporal passes settle after; else it keeps its image.
 */

#include "render.h"
#include "particles.h"
#include "packet_atmosphere.h"
#include "packet_effect.h"
#include "packet_light.h"
#include "packet_material.h"
#include "packet_terrain.h"
#include "packet_water.h"
#include "shadows.h"
#include <math.h>

/** Frames between two sweeps of the views and targets that left the packets */
#define BOX_RENDER_REDRAW_SWEEP (64)

/** Frames a fog volume history takes to settle: the 0.85 blend of BOX_FROXEL_HISTORY_BLEND
 * leaves under 1/256 of a change after them */
#define BOX_RENDER_REDRAW_FOG_FRAMES (35)

/** Most frames a Bloom blend settles in */
#define BOX_RENDER_REDRAW_BLOOM_FRAMES (128)

/** Fraction of a change left once a temporal pass counts as settled */
#define BOX_RENDER_REDRAW_RESIDUAL (1.0 / 256.0)

/** Most seconds an AutoExposure adapts after a change */
#define BOX_RENDER_REDRAW_EXPOSURE_MAX (10.0)

/** What the redraw keeps of a view between frames */
typedef struct box_render_redraw_view_t {
    uint64_t hash;          /**< Hash of what the view showed in its last frame */
    int64_t frame;          /**< Frame the hash is of */
} box_render_redraw_view_t;

/** What the redraw keeps of a target between frames */
typedef struct box_render_redraw_target_t {
    int64_t frame;          /**< Last frame it was in a packet */
    int32_t settle;         /**< Frames it still draws after its last change */
    double settle_until;    /**< World time until which it still draws */
    bool drawn;             /**< Its views drew in a frame since it exists */
} box_render_redraw_target_t;

/** State of the redraw, a world singleton */
typedef struct box_render_redraw_state_t {
    ecs_map_t views;        /**< View entity to box_render_redraw_view_t* */
    ecs_map_t targets;      /**< Target handle to box_render_redraw_target_t* */
    ecs_vec_t changed;      /**< bool per view of the packet: it changed in the frame */
    int64_t backend;        /**< Sum of the backend counters of work views sample */
    box_render_wind_t wind; /**< Wind of the previous frame */
    double time;            /**< World time of the previous frame */
    double game_time;       /**< Game time of the previous frame */
    int64_t swept;          /**< Frame of the last sweep */
} box_render_redraw_state_t;

/** Singleton that owns the redraw state of a world */
typedef struct RenderRedrawState {
    box_render_redraw_state_t *state; /**< The state */
} RenderRedrawState;

static ECS_COMPONENT_DECLARE(RenderRedrawState);
ECS_DECLARE(RenderRedraw);

/** Free the redraw state.
 *
 * @param ptr The state
 */
static void box_render_redraw_free(
    void *ptr)
{
    box_render_redraw_state_t *s = ptr;
    ecs_map_iter_t it = ecs_map_iter(&s->views);
    while (ecs_map_next(&it)) {
        ecs_os_free(ecs_map_ptr(&it));
    }

    it = ecs_map_iter(&s->targets);
    while (ecs_map_next(&it)) {
        ecs_os_free(ecs_map_ptr(&it));
    }

    ecs_map_fini(&s->views);
    ecs_map_fini(&s->targets);
    ecs_vec_fini_t(NULL, &s->changed, bool);
    ecs_os_free(s);
}

/** Add a scene to a list of scenes of the packet once.
 *
 * @param p The packet
 * @param list The list, redraw_changed or redraw_live
 * @param scene The scene
 */
static void box_render_redraw_add(
    box_render_packet_t *p,
    ecs_vec_t *list,
    ecs_entity_t scene)
{
    int32_t i, count = ecs_vec_count(list);
    const ecs_entity_t *scenes = ecs_vec_first_t(list, ecs_entity_t);
    for (i = 0; i < count; i ++) {
        if (scenes[i] == scene) {
            goto done;
        }
    }

    *(ecs_entity_t*)box_render_packet_append(p, list, ECS_SIZEOF(ecs_entity_t)) = scene;
done:
    return;
}

/** Check whether a list of scenes of the packet holds a scene.
 *
 * @param list The list
 * @param scene The scene
 * @return Whether it holds it
 */
static bool box_render_redraw_has(
    const ecs_vec_t *list,
    ecs_entity_t scene)
{
    int32_t i, count = ecs_vec_count(list);
    const ecs_entity_t *scenes = ecs_vec_first_t(list, ecs_entity_t);
    bool result = false;
    for (i = 0; i < count && !result; i ++) {
        result = scenes[i] == scene;
    }

    return result;
}

void box_render_redraw_changed(
    box_render_packet_t *p)
{
    if (p->redraw_mode == BOX_RENDER_REDRAW_ALL) {
        p->redraw_all = true;
    } else if (p->redraw_mode == BOX_RENDER_REDRAW_SCENE) {
        box_render_redraw_add(p, &p->redraw_changed, p->redraw_scene);
    }
}

void box_render_redraw_scene(
    box_render_packet_t *p,
    ecs_entity_t scene)
{
    box_render_redraw_add(p, &p->redraw_changed, scene);
}

void box_render_redraw_live(
    box_render_packet_t *p,
    ecs_entity_t scene)
{
    box_render_redraw_add(p, &p->redraw_live, scene);
}

box_render_redraw_scope_t box_render_redraw_push(
    box_render_packet_t *p,
    box_render_redraw_mode_t mode,
    ecs_entity_t scene)
{
    box_render_redraw_scope_t result = { .mode = p->redraw_mode, .scene = p->redraw_scene };
    p->redraw_mode = mode;
    p->redraw_scene = scene;

    return result;
}

void box_render_redraw_pop(
    box_render_packet_t *p,
    box_render_redraw_scope_t scope)
{
    p->redraw_mode = scope.mode;
    p->redraw_scene = scope.scene;
}

uint64_t box_render_redraw_hash(
    uint64_t hash,
    const void *data,
    ecs_size_t size)
{
    const uint8_t *bytes = data;
    ecs_size_t i = 0;
    uint64_t word;
    for (; i + 8 <= size; i += 8) {
        ecs_os_memcpy(&word, bytes + i, 8);
        hash = (hash ^ word) * 0x9E3779B97F4A7C15ull;
        hash ^= hash >> 29;
    }

    for (; i < size; i ++) {
        hash = (hash ^ bytes[i]) * 0x100000001B3ull;
    }

    return hash;
}

/** Hash the elements of a vector of the packet that a view refers to.
 *
 * @param hash The running hash
 * @param vec The vector
 * @param size Size of an element
 * @param first Index of the first element of the view
 * @param count Elements of the view
 * @return The hash
 */
static uint64_t box_render_redraw_hash_slice(
    uint64_t hash,
    const ecs_vec_t *vec,
    ecs_size_t size,
    int32_t first,
    int32_t count)
{
    if (count > 0 && first >= 0 && first + count <= ecs_vec_count(vec)) {
        hash = box_render_redraw_hash(hash, ecs_vec_get(vec, size, first), size * count);
    }

    return box_render_redraw_hash(hash, &count, ECS_SIZEOF(count));
}

/** Hash what a view shows of the packet besides the content of its scene: its record without
 * the positions of its elements in the vectors of the packet and the cascades that render in
 * the frame, and its elements in those vectors.
 *
 * @param p The packet
 * @param v The view
 * @return The hash
 */
static uint64_t box_render_redraw_view_hash(
    const box_render_packet_t *p,
    const box_render_view_t *v)
{
    box_render_view_t r = *v;
    uint64_t hash = BOX_HASH_SEED;
    r.effect_first = 0;
    r.planet_first = 0;
    r.star_first = 0;
    r.fog_first = 0;
    r.debug_box_first = 0;
    r.debug_pose_first = 0;
    r.planar_first = 0;
    r.outline.data = 0;
    hash = box_render_redraw_hash(hash, &r, ECS_SIZEOF(r));
    hash = box_render_redraw_hash_slice(hash, &p->effects, ECS_SIZEOF(box_render_effect_t),
        v->effect_first, v->effect_count);
    hash = box_render_redraw_hash_slice(hash, &p->planet_atmospheres,
        ECS_SIZEOF(box_render_planet_atmos_t), v->planet_first, v->planet_count);
    hash = box_render_redraw_hash_slice(hash, &p->star_fields,
        ECS_SIZEOF(box_render_star_field_t), v->star_first, v->star_count);
    hash = box_render_redraw_hash_slice(hash, &p->fog_volumes,
        ECS_SIZEOF(box_render_fog_volume_t), v->fog_first, v->fog_count);
    hash = box_render_redraw_hash_slice(hash, &p->planar_reflections,
        ECS_SIZEOF(box_render_planar_t), v->planar_first, v->planar_count);
    hash = box_render_redraw_hash_slice(hash, &p->debug_boxes,
        ECS_SIZEOF(box_render_debug_box_t), v->debug_box_first, v->debug_box_count);
    hash = box_render_redraw_hash_slice(hash, &p->debug_poses, ECS_SIZEOF(mat4),
        v->debug_pose_first, v->debug_pose_count);
    if (v->outline.count > 0) {
        uint32_t size = (uint32_t)v->outline.count * (uint32_t)sizeof(box_render_outline_t);
        if (v->outline.data + size <= (uint32_t)ecs_vec_count(&p->data)) {
            hash = box_render_redraw_hash(hash, ecs_vec_get_t(&p->data, uint8_t,
                (int32_t)v->outline.data), (ecs_size_t)size);
        }
    }

    return hash;
}

/** Get the frames a view draws after a change for its temporal passes to settle: the blend of
 * its Bloom, the history of its fog volumes and the frames its cascades take to all render with
 * a new light direction under their refresh budget.
 *
 * @param p The packet
 * @param v The view
 * @param seconds Receives the seconds its AutoExposure adapts after a change, at least its
 *   value on entry
 * @return The frames
 */
static int32_t box_render_redraw_settle(
    const box_render_packet_t *p,
    const box_render_view_t *v,
    double *seconds)
{
    int32_t result = 0, i;
    if (v->fog_count > 0) {
        result = BOX_RENDER_REDRAW_FOG_FRAMES;
    }

    int32_t frames = box_render_shadow_refresh_frames(&v->shadows);
    result = frames > result ? frames : result;

    for (i = 0; i < v->effect_count; i ++) {
        int32_t index = v->effect_first + i;
        if (index < 0 || index >= ecs_vec_count(&p->effects)) {
            break;
        }

        const box_render_effect_t *e = ecs_vec_get_t(&p->effects, box_render_effect_t, index);
        if (e->kind == BOX_RENDER_EFFECT_BLOOM && e->bloom.temporal > 0.0f) {
            double t = glm_min(e->bloom.temporal, 0.95);
            double frames = ceil(log(BOX_RENDER_REDRAW_RESIDUAL) / log(t));
            int32_t n = (int32_t)glm_min(frames, BOX_RENDER_REDRAW_BLOOM_FRAMES);
            result = n > result ? n : result;
        }

        if (e->exposure) {
            double speed = glm_min(e->auto_exposure.speed_up, e->auto_exposure.speed_down);
            if (speed > 0) {
                *seconds = glm_max(*seconds, glm_min(-log(BOX_RENDER_REDRAW_RESIDUAL) / speed,
                    BOX_RENDER_REDRAW_EXPOSURE_MAX));
            }
        }
    }

    return result;
}

/** Sum the backend counters of the work of the backend itself that views sample: pipelines and
 * shader modules that became ready, texture graph evaluations and blends, atmosphere LUTs, cloud
 * domes, texture blend arrays and probe captures.
 *
 * @param world The world
 * @return The sum, 0 without the GPU backend
 */
static int64_t box_render_redraw_backend(
    ecs_world_t *world)
{
    box_render_gpu_stats_t stats;
    int64_t result = 0;
    if (box_render_gpu_stats(world, &stats)) {
        const box_render_gpu_counters_t *c = &stats.count;
        result = c->pipelines + c->compiles + c->shader_errors + c->texture_graph_evaluations +
            c->texture_graph_blends + c->atmosphere_builds + c->cloud_dome_rows +
            c->blend_builds + c->probes;
    }

    return result;
}

/** Add the scenes whose content moves with time in the frame: the scenes of particles that
 * simulate, of water ripples and spectra, and of the views whose scene has a shader that the
 * wind, the time of the materials or the game clock of skins moves, when it moved.
 *
 * @param s The state
 * @param p The packet
 */
static void box_render_redraw_time(
    box_render_redraw_state_t *s,
    box_render_packet_t *p)
{
    int32_t i;
    bool time = p->effect_time != s->time;
    bool game = p->game_time != s->game_time;
    box_render_wind_t wind = p->wind;
    bool blows = memcmp(&wind, &s->wind, sizeof(wind)) != 0;
    for (i = 0; i < ecs_vec_count(&p->particles); i ++) {
        const box_render_particle_pool_t *pool = ecs_vec_get_t(
            &p->particles, box_render_particle_pool_t, i);
        if (pool->block.acceleration[3] > 0.0f) {
            box_render_redraw_live(p, pool->scene);
        }
    }

    for (i = 0; i < ecs_vec_count(&p->water_ripples); i ++) {
        const box_render_water_ripples_t *r = ecs_vec_get_t(
            &p->water_ripples, box_render_water_ripples_t, i);
        if (r->steps > 0) {
            box_render_redraw_live(p, r->scene);
        }
    }

    for (i = 0; time && i < ecs_vec_count(&p->water_spectra); i ++) {
        box_render_redraw_live(p, ecs_vec_get_t(
            &p->water_spectra, box_render_water_spectrum_t, i)->scene);
    }

    for (i = 0; blows && i < ecs_vec_count(&p->grasses); i ++) {
        box_render_redraw_live(p, ecs_vec_get_t(&p->grasses, box_render_grass_t, i)->scene);
    }

    for (i = 0; i < ecs_vec_count(&p->views); i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
        uint32_t f = v->scene_features;
        if ((blows && (f & BOX_RENDER_FEATURE_WIND)) ||
            (time && (f & (BOX_RENDER_FEATURE_TEXTURE_SCROLL | BOX_RENDER_FEATURE_WATER |
                BOX_RENDER_FEATURE_DISTORTION))) ||
            (game && (f & BOX_RENDER_FEATURE_VERTEX_DATA)))
        {
            box_render_redraw_live(p, v->scene);
        }
    }

    for (i = 0; i < ecs_vec_count(&p->shadow_atlases); i ++) {
        const box_render_shadow_atlas_t *a = ecs_vec_get_t(
            &p->shadow_atlases, box_render_shadow_atlas_t, i);
        int32_t t;
        for (t = 0; t < a->count; t ++) {
            int32_t index = a->first + t;
            if (index >= 0 && index < ecs_vec_count(&p->shadow_tiles) &&
                ecs_vec_get_t(&p->shadow_tiles, box_render_shadow_tile_t, index)->render)
            {
                box_render_redraw_scene(p, a->scene);
                break;
            }
        }
    }

    s->time = p->effect_time;
    s->game_time = p->game_time;
    s->wind = wind;
}

/** Hash every view of the packet and tell which changed since the previous frame.
 *
 * @param s The state
 * @param p The packet
 */
static void box_render_redraw_views(
    box_render_redraw_state_t *s,
    const box_render_packet_t *p)
{
    int32_t i, count = ecs_vec_count(&p->views);
    ecs_vec_set_count_t(NULL, &s->changed, bool, count);
    for (i = 0; i < count; i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
        bool *changed = ecs_vec_get_t(&s->changed, bool, i);
        box_render_redraw_view_t *r = v->view ? ecs_map_get_deref(
            &s->views, box_render_redraw_view_t, v->view) : NULL;
        if (!v->view) {
            *changed = true;
            continue;
        }

        uint64_t hash = box_render_redraw_view_hash(p, v);
        if (!r) {
            r = ecs_os_calloc_t(box_render_redraw_view_t);
            ecs_map_insert_ptr(&s->views, v->view, r);
            *changed = true;
        } else {
            *changed = r->frame != p->frame && r->hash != hash;
        }

        r->hash = hash;
        r->frame = p->frame;
    }
}

/** Check whether a view of a target changed in the frame.
 *
 * @param s The state
 * @param p The packet
 * @param frame The target
 * @param all Every scene changed
 * @param live_all Content of every scene moves with time
 * @param settle Receives the frames the views settle in, at least its value on entry
 * @param seconds Receives the seconds the views settle in, at least its value on entry
 * @return Whether a view changed
 */
static bool box_render_redraw_target_changed(
    const box_render_redraw_state_t *s,
    const box_render_packet_t *p,
    const box_render_target_t *frame,
    bool all,
    bool live_all,
    int32_t *settle,
    double *seconds)
{
    int32_t i, count = ecs_vec_count(&p->views);
    bool result = all || live_all || frame->capture_size;
    for (i = 0; i < count; i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
        if (!box_render_target_has_view(frame, v)) {
            continue;
        }

        ecs_entity_t lit = v->light_settings.scene;
        result = result || *ecs_vec_get_t(&s->changed, bool, i) ||
            box_render_redraw_has(&p->redraw_changed, v->scene) ||
            box_render_redraw_has(&p->redraw_changed, lit) ||
            box_render_redraw_has(&p->redraw_changed, v->place) ||
            box_render_redraw_has(&p->redraw_live, v->scene) ||
            box_render_redraw_has(&p->redraw_live, lit) ||
            box_render_redraw_has(&p->redraw_live, v->place);
        int32_t n = box_render_redraw_settle(p, v, seconds);
        *settle = n > *settle ? n : *settle;
    }

    return result;
}

/** Forget the views and targets that were in no packet since the last sweep.
 *
 * @param s The state
 * @param frame The frame
 */
static void box_render_redraw_sweep(
    box_render_redraw_state_t *s,
    int64_t frame)
{
    ecs_map_iter_t it = ecs_map_iter(&s->views);
    while (ecs_map_next(&it)) {
        box_render_redraw_view_t *v = ecs_map_ptr(&it);
        if (frame - v->frame > BOX_RENDER_REDRAW_SWEEP) {
            ecs_os_free(v);
            ecs_map_remove(&s->views, ecs_map_key(&it));
        }
    }

    it = ecs_map_iter(&s->targets);
    while (ecs_map_next(&it)) {
        box_render_redraw_target_t *t = ecs_map_ptr(&it);
        if (frame - t->frame > BOX_RENDER_REDRAW_SWEEP) {
            ecs_os_free(t);
            ecs_map_remove(&s->targets, ecs_map_key(&it));
        }
    }

    s->swept = frame;
}

/** Decide for every target of the packet that redraws on change whether its views draw.
 *
 * @param it The iterator of the system
 */
static void BoxRenderRedrawResolve(
    ecs_iter_t *it)
{
    box_render_redraw_state_t *s = ecs_singleton_get(it->world, RenderRedrawState)->state;
    box_render_packet_t *p = box_render_packet(it->world);
    int64_t backend = box_render_redraw_backend(it->world);
    int32_t i;
    bool all = p->redraw_all || backend != s->backend || p->startup;
    box_render_redraw_time(s, p);
    box_render_redraw_views(s, p);
    for (i = 0; i < ecs_vec_count(&p->targets); i ++) {
        box_render_target_t *frame = ecs_vec_get_t(&p->targets, box_render_target_t, i);
        box_render_redraw_target_t *t = ecs_map_get_deref(
            &s->targets, box_render_redraw_target_t, frame->handle);
        int32_t settle = 0;
        double seconds = 0;
        if (!frame->on_demand) {
            continue;
        }

        if (!t) {
            t = ecs_os_calloc_t(box_render_redraw_target_t);
            ecs_map_insert_ptr(&s->targets, frame->handle, t);
        }

        bool changed = box_render_redraw_target_changed(s, p, frame, all, p->redraw_live_all,
            &settle, &seconds) || frame->changed || !t->drawn || t->frame != p->frame - 1;
        if (changed) {
            t->settle = settle;
            t->settle_until = p->time + seconds;
        } else if (t->settle > 0 || p->time < t->settle_until) {
            t->settle = t->settle > 0 ? t->settle - 1 : 0;
        } else {
            frame->keep = true;
        }

        t->drawn |= !frame->keep;
        t->frame = p->frame;
    }

    s->backend = backend;
    if (p->frame - s->swept >= BOX_RENDER_REDRAW_SWEEP) {
        box_render_redraw_sweep(s, p->frame);
    }
}

void box_render_redraw_init(
    ecs_world_t *world)
{
    ECS_COMPONENT_DEFINE(world, RenderRedrawState);
    box_state_hooks(world, RenderRedrawState, box_render_redraw_free);
    box_render_redraw_state_t *s = ecs_os_calloc_t(box_render_redraw_state_t);
    ecs_map_init(&s->views, NULL);
    ecs_map_init(&s->targets, NULL);
    ecs_vec_init_t(NULL, &s->changed, bool, 0);
    s->time = -1;
    s->game_time = -1;
    ecs_singleton_set(world, RenderRedrawState, { .state = s });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "redraw.Resolve" }),
        .phase = RenderRedraw,
        .run = BoxRenderRedrawResolve
    });
}
