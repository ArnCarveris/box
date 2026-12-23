/**
 * @file render/probe_scenes.c
 * @brief The scenes of an extract that captures probes as a frame budget allows.
 */

#include "probe_scenes.h"
#include "environment.h"
#include <string.h>

void box_probe_scenes_init(
    box_probe_scenes_t *r,
    const box_probe_scenes_desc_t *desc)
{
    ecs_os_memset_t(r, 0, box_probe_scenes_t);
    r->desc = *desc;
    r->probe_ms = BOX_RENDER_PROBE_MS;
    ecs_vec_init(NULL, &r->scenes, desc->size, 0);
    ecs_vec_init_t(NULL, &r->results, box_render_bake_result_t, 0);
    box_render_handles_init(&r->handles, desc->first_handle);
}

/** Free what the record of a scene owns.
 *
 * @param r The scenes
 * @param s The scene
 */
static void box_probe_scene_fini(
    const box_probe_scenes_t *r,
    box_probe_scene_t *s)
{
    if (r->desc.fini) {
        r->desc.fini(s);
    }

    ecs_vec_fini_t(NULL, &s->cameras, vec3);
}

void box_probe_scenes_fini(
    box_probe_scenes_t *r)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&r->scenes); i ++) {
        box_probe_scene_fini(r, box_probe_scenes_get(r, i));
    }

    ecs_vec_fini(NULL, &r->scenes, r->desc.size);
    ecs_vec_fini_t(NULL, &r->results, box_render_bake_result_t);
    box_render_handles_fini(&r->handles);
}

int32_t box_probe_scenes_count(
    const box_probe_scenes_t *r)
{
    return ecs_vec_count(&r->scenes);
}

void* box_probe_scenes_get(
    const box_probe_scenes_t *r,
    int32_t index)
{
    return ecs_vec_get(&r->scenes, r->desc.size, index);
}

void* box_probe_scenes_find(
    const box_probe_scenes_t *r,
    ecs_entity_t scene)
{
    box_probe_scene_t *result = NULL;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&r->scenes); i ++) {
        box_probe_scene_t *s = box_probe_scenes_get(r, i);
        if (s->scene == scene) {
            result = s;
            break;
        }
    }

    return result;
}

bool box_probe_scenes_begin(
    box_probe_scenes_t *r,
    const box_render_packet_t *p)
{
    bool result = p->generation != r->generation;
    int32_t i;
    r->generation = p->generation;
    for (i = 0; i < ecs_vec_count(&r->scenes); i ++) {
        box_probe_scene_t *s = box_probe_scenes_get(r, i);
        s->seen = false;
        s->viewed = false;
        s->sent &= !result;
        ecs_vec_clear(&s->cameras);
    }

    return result;
}

void* box_probe_scenes_take(
    box_probe_scenes_t *r,
    ecs_entity_t scene,
    ecs_entity_t entity)
{
    box_probe_scene_t *result = box_probe_scenes_find(r, scene);
    if (!result) {
        result = ecs_vec_append(NULL, &r->scenes, r->desc.size);
        ecs_os_memset(result, 0, r->desc.size);
        result->scene = scene;
        ecs_vec_init_t(NULL, &result->cameras, vec3, 0);
        if (r->desc.init) {
            r->desc.init(result);
        }
    } else if (result->seen) {
        result = NULL;
        goto done;
    }

    result->seen = true;
    result->entity = entity;
done:
    return result;
}

void box_probe_scenes_sweep(
    box_probe_scenes_t *r,
    box_render_packet_t *p)
{
    ecs_size_t size = r->desc.size;
    int32_t i;
    for (i = ecs_vec_count(&r->scenes) - 1; i >= 0; i --) {
        box_probe_scene_t *s = box_probe_scenes_get(r, i);
        int32_t last = ecs_vec_count(&r->scenes) - 1;
        if (s->seen) {
            continue;
        }

        r->desc.release(&r->handles, p, s);
        box_probe_scene_fini(r, s);
        if (i != last) {
            ecs_os_memcpy(s, box_probe_scenes_get(r, last), size);
        }

        ecs_vec_remove_last(&r->scenes);
    }
}

void box_probe_scenes_views(
    box_probe_scenes_t *r,
    box_render_packet_t *p)
{
    int32_t i, k, count = ecs_vec_count(&p->views);
    for (i = 0; i < count; i ++) {
        box_render_view_t *rv = ecs_vec_get_t(&p->views, box_render_view_t, i);
        box_probe_scene_t *s = box_probe_scenes_find(r, rv->scene);
        if (!s) {
            continue;
        }

        float *camera = *ecs_vec_append_t(NULL, &s->cameras, vec3);
        for (k = 0; k < 3; k ++) {
            camera[k] = (float)((double)box_render_view_cull_transform(rv)[3][k] +
                p->origin[k]);
        }

        if (!s->viewed && !rv->lights.apart) {
            s->view = rv->lights;
            s->viewed = true;
        }
    }
}

void box_probe_scene_environment(
    ecs_world_t *world,
    box_probe_scene_t *s,
    ecs_entity_t source)
{
    uint32_t handle = source ? box_render_environment_handle(world, source) : 0;
    int32_t content = handle ? box_render_environment_captured(world, source) : 0;
    s->env_handle = content ? handle : 0;
    s->env_content = content;
}

void box_probe_scenes_timing(
    box_probe_scenes_t *r,
    ecs_world_t *world,
    box_probe_timing_t timing)
{
    box_render_bake_timing_t t;
    if (!timing(world, &t) || t.probes <= 0) {
        goto done;
    }

    float per = (float)(t.ms / (double)t.probes);
    r->probe_ms = r->measured ? r->probe_ms + (per - r->probe_ms) * BOX_RENDER_PROBE_SMOOTHING
        : per;
    r->probe_ms = glm_max(r->probe_ms, 1e-3f);
    r->measured = true;
done:
    return;
}

int32_t box_probe_scene_budget(
    const box_probe_scenes_t *r,
    box_probe_scene_t *s,
    int32_t max)
{
    float probes = s->credit + s->budget_ms / r->probe_ms;
    int32_t result = max;
    if (probes < (float)max) {
        result = probes < 1.0f ? 1 : (int32_t)probes;
    }

    s->credit = probes > (float)result && result < max ? probes - (float)result : 0.0f;

    return result;
}

const void* box_probe_scene_status(
    const ecs_world_t *world,
    const box_probe_scene_t *s,
    ecs_id_t component)
{
    return s->entity && ecs_is_alive(world, s->entity)
        ? ecs_get_id(world, s->entity, component)
        : NULL;
}

bool box_probe_scene_error_same(
    const box_probe_scene_t *s,
    const char *error)
{
    return s->error ? error && !strcmp(error, s->error) : !error;
}

void box_probe_scenes_report(
    ecs_world_t *world,
    box_probe_scenes_t *r,
    const char *task,
    bool busy,
    int32_t done,
    int32_t total)
{
    if (busy) {
        box_task_report(world, task, false, done, total);
        r->task = true;
        r->task_total = total;
        r->task_finished = false;
    } else if (r->task && !r->task_finished) {
        box_task_report(world, task, false, r->task_total, r->task_total);
        r->task_finished = true;
    } else if (r->task) {
        box_task_report(world, task, false, 0, BOX_TASK_END);
        r->task = false;
        r->task_finished = false;
    }
}
