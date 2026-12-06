/**
 * @file render/render.c
 * @brief Registers the box.render module, its extract phases, the view extract and the submit.
 */

#define BOX_RENDER_IMPL
#include "environment.h"
#include "atmosphere.h"
#include "bake.h"
#include "effects.h"
#include "lights.h"
#include "particles.h"
#include "reflect.h"
#include "shadows.h"
#include "transitions.h"
#include "captures.h"
#include "textures.h"
#include "packet_light.h"
#include "packet_material.h"
#include "packet_probe.h"
#include "packet_texture_graph.h"
#include "packet_transition.h"
#include "packet_water.h"
#include "render_test.h"
#include "water.h"
#include "wind.h"
#include <math.h>
#include <stdlib.h>

/** Aspect ratio the frustum of a camera that follows its surface is assumed to have at most,
 * so a shape it may see is never left out */
#define BOX_RENDER_FRUSTUM_ASPECT (4.0f)

/** Whether the main thread renders by default: in the browser there is no render thread */
#ifdef __EMSCRIPTEN__
#define BOX_RENDER_MAIN_THREAD (true)
#else
#define BOX_RENDER_MAIN_THREAD (false)
#endif

/** Singleton that owns the packet ring of a world */
typedef struct RenderRing {
    box_render_ring_t *ring; /**< The ring */
} RenderRing;

ECS_COMPONENT_DECLARE(RenderRing);
ECS_DECLARE(RenderExtract);
ECS_DECLARE(RenderSubmit);

/** Stop the render thread and free the ring.
 *
 * @param ptr The ring
 */
static void box_render_ring_release(
    void *ptr)
{
    box_render_ring_free(ptr);
}

/** Get the packet ring of a world.
 *
 * @param world The world or a stage
 * @return The ring
 */
static box_render_ring_t* box_render_get_ring(
    const ecs_world_t *world)
{
    const RenderRing *ring = ecs_singleton_get(world, RenderRing);
    ecs_assert(ring != NULL, ECS_INVALID_OPERATION, "box.render is not imported");

    return ring->ring;
}

bool box_render_load(
    const ecs_world_t *world,
    double *busy,
    double *wait)
{
    const RenderRing *ring = ecs_id(RenderRing) ? ecs_singleton_get(world, RenderRing) : NULL;
    bool result = ring && ring->ring;
    *busy = 0;
    *wait = 0;
    if (result) {
        box_render_ring_load(ring->ring, busy, wait);
    }

    return result;
}

box_render_packet_t* box_render_packet(
    ecs_world_t *world)
{
    box_render_ring_t *ring = box_render_get_ring(world);
    box_render_packet_t *result = box_render_ring_current(ring);
    if (!result) {
        const ecs_world_t *real = ecs_get_world(world);
        const ecs_world_info_t *info = ecs_get_world_info(real);
        const App *app = ecs_id(App) ? ecs_singleton_get(real, App) : NULL;
        box_transform_movers_t *movers = box_transform_movers(real);
        int64_t acquired, released;
        result = box_render_ring_acquire(ring);
        box_render_ring_fence(ring, &acquired, &released);
        if (movers) {
            box_transform_movers_fence(movers, acquired, released);
        }

        result->frame = info->frame_count_total;
        result->time = info->world_time_total;
        box_render_origin(real, result->origin);
        result->delta = info->delta_time;
        result->game_time = box_game_time(real);
        result->game_delta = box_game_delta(real);
        result->fps = ecs_id(App) ? box_app_fps(real) : 0;
        result->headless = app && app->headless;
        result->spread = !app || !app->headless || app->async_loads;
    }

    return result;
}

void box_render_set_backend(
    ecs_world_t *world,
    const box_render_backend_t *backend)
{
    box_render_ring_set_backend(box_render_get_ring(world), backend);
}

const box_render_backend_t* box_render_get_backend(
    const ecs_world_t *world)
{
    return box_render_ring_backend(box_render_get_ring(world));
}

void box_render_use_gpu(
    ecs_world_t *world)
{
    box_render_ring_t *ring = box_render_get_ring(world);
#ifdef BOX_RENDER_WGPU
    if (box_render_ring_is_default(ring)) {
        const App *app = ecs_id(App) ? ecs_singleton_get(world, App) : NULL;
        box_render_gpu_backend_desc_t desc = {
            .no_shader_cache = app && app->no_shader_cache,
            .clear_shader_cache = app && app->clear_shader_cache
        };
        box_render_backend_t backend = box_render_gpu_backend(&desc);
        box_render_ring_set_backend(ring, &backend);
    }
#else
    (void)ring;
#endif
}

void box_render_pause(
    ecs_world_t *world,
    bool paused)
{
    box_render_ring_pause(box_render_get_ring(world), paused);
}

void box_render_sync(
    ecs_world_t *world)
{
    box_render_ring_t *ring = box_render_get_ring(world);
    RenderStatus *status = ecs_singleton_get_mut(world, RenderStatus);
    box_render_ring_sync(ring);
    if (status) {
        box_render_ring_status(ring, status);
    }
}

box_render_transition_table_t* box_render_transition_table_get(
    ecs_world_t *world)
{
    return box_render_ring_transitions(box_render_get_ring(world));
}

int32_t box_render_transition_test_active(
    ecs_world_t *world)
{
    return box_render_transition_table_active(box_render_transition_table_get(world));
}

/** Wait for the packets in flight before the world is deleted, so that the captures they
 * write land before the fini actions registered later, such as the removal of
 * AppStatus.tmp_dir, run.
 *
 * @param world The world
 * @param ctx Unused
 */
static void box_render_fini(
    ecs_world_t *world,
    void *ctx)
{
    (void)ctx;
    box_render_ring_sync(box_render_get_ring(world));
}

/** Apply new render settings before the next frame acquires its packet.
 *
 * @param it The iterator of the observer
 */
static void BoxRenderSettingsOnSet(
    ecs_iter_t *it)
{
    const RenderSettings *settings = ecs_field(it, RenderSettings, 0);
    box_render_ring_configure(box_render_get_ring(it->world), settings);
}

/** Order two views by View.order, then by creation, which is the order of their entity ids.
 *
 * @param a The first view
 * @param b The second view
 * @return Negative when a renders first, positive when b does
 */
static int box_render_view_compare(
    const void *a,
    const void *b)
{
    const box_render_view_t *x = a;
    const box_render_view_t *y = b;

    return box_view_compare(x->order, x->view, y->order, y->view);
}

/** Get the BOX_RENDER_FEATURE_* bits of the lighting features of a Scene and of the material
 * features of one of its shaders.
 *
 * @param f The Scene
 * @param m The material features of the shader
 * @return The features
 */
static uint32_t box_render_features_of(
    const Scene *f,
    const ShaderFeatures *m)
{
    uint32_t result = 0;
    result |= f->baked ? BOX_RENDER_FEATURE_BAKED : 0u;
    result |= f->reflections ? BOX_RENDER_FEATURE_REFLECTIONS : 0u;
    result |= f->punctual_shadows ? BOX_RENDER_FEATURE_PUNCTUAL_SHADOWS : 0u;
    result |= f->cookies ? BOX_RENDER_FEATURE_COOKIES : 0u;
    result |= f->environment ? BOX_RENDER_FEATURE_ENVIRONMENT : 0u;
    result |= f->aerial_perspective ? BOX_RENDER_FEATURE_AERIAL : 0u;
    result |= f->planar_reflections ? BOX_RENDER_FEATURE_PLANAR : 0u;
    result |= f->planet_light ? BOX_RENDER_FEATURE_PLANET_LIGHT : 0u;
    result |= m->sheen ? BOX_RENDER_FEATURE_SHEEN : 0u;
    result |= m->clear_coat ? BOX_RENDER_FEATURE_CLEAR_COAT : 0u;
    result |= m->anisotropy ? BOX_RENDER_FEATURE_ANISOTROPY : 0u;
    result |= m->diffuse_transmission ? BOX_RENDER_FEATURE_DIFFUSE_TRANSMISSION : 0u;
    result |= m->triplanar ? BOX_RENDER_FEATURE_TRIPLANAR : 0u;
    result |= m->fresnel ? BOX_RENDER_FEATURE_FRESNEL : 0u;
    result |= m->transmission ? BOX_RENDER_FEATURE_TRANSMISSION : 0u;
    result |= m->texture_blend ? BOX_RENDER_FEATURE_TEXTURE_BLEND : 0u;
    result |= m->alpha_cutout ? BOX_RENDER_FEATURE_ALPHA_CUTOUT : 0u;
    result |= m->blend_modes ? BOX_RENDER_FEATURE_BLEND_MODES : 0u;
    result |= m->water ? BOX_RENDER_FEATURE_WATER : 0u;
    result |= m->texture_scroll ? BOX_RENDER_FEATURE_TEXTURE_SCROLL : 0u;
    result |= m->distortion ? BOX_RENDER_FEATURE_DISTORTION : 0u;
    result |= m->wind ? BOX_RENDER_FEATURE_WIND : 0u;
    result |= m->texture_layers ? BOX_RENDER_FEATURE_TEXTURE_LAYERS : 0u;

    return result;
}

/** Get the Scene of a scene root, the singleton for the default scene.
 *
 * @param world The world
 * @param scene The scene root, 0 for the default scene
 * @return The Scene, NULL without one
 */
static const Scene* box_render_scene_get(
    const ecs_world_t *world,
    ecs_entity_t scene)
{
    return scene && ecs_is_alive(world, scene)
        ? ecs_get(world, scene, Scene)
        : ecs_singleton_get(world, Scene);
}

uint32_t box_render_scene_features(
    const ecs_world_t *world,
    ecs_entity_t scene)
{
    const Scene *f = box_render_scene_get(world, scene);

    return f ? box_render_features_of(f, &f->shader_features.Extended) : 0u;
}

uint32_t box_render_terrain_features(
    const ecs_world_t *world,
    ecs_entity_t scene)
{
    const uint32_t terrain = BOX_RENDER_FEATURE_TEXTURE_BLEND | BOX_RENDER_FEATURE_TRIPLANAR |
        BOX_RENDER_FEATURE_TEXTURE_LAYERS;
    const Scene *f = box_render_scene_get(world, scene);
    uint32_t result = f ? box_render_features_of(f, &f->shader_features.Terrain) : 0u;

    return result & (BOX_RENDER_FEATURE_LIGHTING | BOX_RENDER_FEATURE_PLANET_LIGHT | terrain);
}

/** Get the features of a view: those of its scene without the lighting ones its LightSettings
 * turn off (baked, reflections, atmosphere), and the depth prepass.
 *
 * @param world The world
 * @param scene The scene the view draws
 * @param lighting The LightSettings of the view, NULL for a view without a View
 * @return The features
 */
static uint32_t box_render_view_features(
    const ecs_world_t *world,
    ecs_entity_t scene,
    const LightSettings *lighting)
{
    uint32_t result = box_render_scene_features(world, scene) | BOX_RENDER_FEATURE_DEPTH_PREPASS;
    if (lighting) {
        result &= lighting->baked ? ~0u : ~BOX_RENDER_FEATURE_BAKED;
        result &= lighting->reflections ? ~0u : ~BOX_RENDER_FEATURE_REFLECTIONS;
        result &= lighting->atmosphere ? ~0u : ~BOX_RENDER_FEATURE_AERIAL;
        result &= lighting->depth_prepass ? ~0u : ~BOX_RENDER_FEATURE_DEPTH_PREPASS;
    }

    return result;
}

void box_render_handles_init(
    box_render_handles_t *h,
    uint32_t first)
{
    ecs_vec_init_t(NULL, &h->free, uint32_t, 0);
    h->next = first;
}

void box_render_handles_fini(
    box_render_handles_t *h)
{
    ecs_vec_fini_t(NULL, &h->free, uint32_t);
}

uint32_t box_render_handles_take(
    box_render_handles_t *h)
{
    uint32_t result;
    if (ecs_vec_count(&h->free)) {
        result = *ecs_vec_last_t(&h->free, uint32_t);
        ecs_vec_remove_last(&h->free);
    } else {
        result = h->next ++;
    }

    return result;
}

void box_render_handles_release(
    box_render_handles_t *h,
    uint32_t handle)
{
    *ecs_vec_append_t(NULL, &h->free, uint32_t) = handle;
}

void box_render_view_init(
    const ecs_world_t *world,
    box_render_view_t *v,
    ecs_entity_t e,
    const View *view,
    ecs_entity_t scene)
{
    ecs_os_memset_t(v, 0, box_render_view_t);
    v->view = e;
    v->scene = scene;
    v->scene_features = box_render_scene_features(world, scene);
    v->features = box_render_view_features(world, scene, view ? &view->lighting : NULL);
    v->light_settings.scene = scene;
    if (!view) {
        v->cull.enabled = true;
        v->cull.min_dimension = BOX_RENDER_CULL_MIN_DIMENSION;
        goto done;
    }

    v->order = view->order;
    v->clear = view->clear;
    v->debug = view->debug;
    v->light_settings = view->lighting;
    v->light_settings.scene = view->lighting.scene ? view->lighting.scene : scene;
    v->shadow_settings = view->shadows;
    box_render_lod_settings(&view->lod, &v->lod);
    v->cull.enabled = view->culling.enabled;
    v->cull.occlusion = view->culling.enabled && view->culling.occlusion &&
        view->debug.wireframe != WireframeOnly;
    v->cull.min_dimension = view->culling.min_dimension_px;
    v->cull.bounds = view->culling.enabled && view->culling.bounds;
done:
    return;
}

void box_render_view_frustum(
    box_render_view_t *v)
{
    const Camera *c = box_render_view_cull_camera(v);
    bool sides = !c->ortho || c->ortho_scale <= 0;
    float aspect = c->aspect_ratio > 0 ? c->aspect_ratio : BOX_RENDER_FRUSTUM_ASPECT;
    box_render_frustum_t *f = &v->frustum;
    mat4 proj, m;
    int32_t i, j;
    box_camera_projection(c, aspect, 1.0f, proj);
    glm_mat4_mul(proj, box_render_view_cull_matrix(v), m);
    f->count = 0;
    for (i = sides ? 0 : 4; i < 6; i ++) {
        vec4 plane;
        for (j = 0; j < 4; j ++) {
            if (i < 4) {
                plane[j] = m[j][3] + ((i & 1) ? -1.0f : 1.0f) * m[j][i / 2];
            } else {
                plane[j] = i == 4 ? m[j][3] - m[j][2] : m[j][2];
            }
        }

        float len = sqrtf(plane[0] * plane[0] + plane[1] * plane[1] + plane[2] * plane[2]);
        if (len > 1e-12f) {
            glm_vec4_scale(plane, 1.0f / len, f->planes[f->count ++]);
        }
    }
}

bool box_render_frustum_sees(
    const box_render_frustum_t *f,
    const float *center,
    float radius,
    const float (*axes)[4],
    const float *extent)
{
    bool result = true;
    int32_t i, k;
    for (i = 0; i < f->count && result; i ++) {
        const float *plane = f->planes[i];
        float r = radius;
        if (axes) {
            r = 0;
            for (k = 0; k < 3; k ++) {
                r += extent[k] * fabsf(plane[0] * axes[k][0] + plane[1] * axes[k][1] +
                    plane[2] * axes[k][2]);
            }
        }

        result = plane[0] * center[0] + plane[1] * center[1] + plane[2] * center[2] +
            plane[3] >= -r;
    }

    return result;
}

bool box_render_view_sees(
    const box_render_view_t *v,
    const float *center,
    float radius)
{
    return box_render_frustum_sees(&v->frustum, center, radius, NULL, NULL);
}

/** Capture the camera of a frozen view in the first frame it renders, and write its frozen camera
 * to the packet.
 *
 * @param world The world
 * @param p The packet
 * @param v The view in the packet, with its camera
 * @param transform The world transform of its camera, NULL for none
 */
static void box_render_extract_freeze(
    ecs_world_t *world,
    box_render_packet_t *p,
    box_render_view_t *v,
    const WorldTransform *transform)
{
    ViewFreeze *f = ecs_get_mut(world, v->view, ViewFreeze);
    if (!f) {
        goto done;
    }

    if (!f->captured) {
        float width = 0, height = 0;
        bool sized = box_surface_view_size(world, NULL, v->view, &width, &height) &&
            width > 0 && height > 0;
        f->captured = true;
        f->camera = v->camera;
        f->frame = p->frame;
        f->settings = v->camera_data;
        if (sized && f->settings.aspect_ratio <= 0) {
            f->settings.aspect_ratio = width / height;
        }

        if (sized && f->settings.ortho && f->settings.ortho_scale > 0) {
            f->settings.ortho_height = height / f->settings.ortho_scale;
            f->settings.ortho_scale = 0;
        }

        if (transform) {
            f->transform = *transform;
        } else {
            f->transform = (WorldTransform){ .basis = GLM_MAT3_IDENTITY_INIT };
        }
    }

    v->freeze.enabled = true;
    v->freeze.frame = f->frame;
    v->freeze.camera_data = f->settings;
    box_transform_mat4(&f->transform, p->origin, v->freeze.camera_transform);
    glm_mat4_inv(v->freeze.camera_transform, v->freeze.view_matrix);
done:
    return;
}

/** Describe a view whose camera has a Camera in the packet.
 *
 * @param world The world
 * @param p The packet
 * @param e The view entity
 * @param view The view
 */
static void box_render_extract_view(
    ecs_world_t *world,
    box_render_packet_t *p,
    ecs_entity_t e,
    const View *view)
{
    ecs_entity_t camera = view->camera;
    const Camera *data = camera && ecs_is_alive(world, camera)
        ? ecs_get(world, camera, Camera)
        : NULL;
    if (!data) {
        goto done;
    }

    WorldTransform transform_buf;
    const WorldTransform *transform = box_transform_world(world, camera, &transform_buf);
    box_render_view_t *v = box_render_packet_append_t(p, views, box_render_view_t);
    box_render_view_init(world, v, e, view, box_view_scene_of(world, camera));
    v->camera = camera;
    v->parent = ecs_get_parent(world, e);
    v->camera_data = *data;
    v->history_reset = ecs_has_id(world, e, HistoryReset);
    if (transform) {
        box_transform_mat4(transform, p->origin, v->camera_transform);
    } else {
        glm_mat4_identity(v->camera_transform);
    }

    glm_mat4_inv(v->camera_transform, v->view_matrix);
    box_render_extract_freeze(world, p, v, transform);
    box_render_view_frustum(v);
    box_render_packet_view_use(p, v);
done:
    return;
}

/* LodSettings.distances holds one distance per level */
typedef char box_render_lod_distances_t[
    sizeof(((LodSettings*)0)->distances) == BOX_LOD_LEVELS_MAX * sizeof(float) ? 1 : -1];

void box_render_lod_settings(
    const LodSettings *settings,
    LodSettings *out)
{
    int32_t levels = settings->levels > BOX_LOD_LEVELS_MAX ? BOX_LOD_LEVELS_MAX :
        settings->levels;
    float previous = 0.0f;
    *out = (LodSettings){0};
    out->levels = levels > 1 ? levels : 0;
    for (int32_t i = 1; i < out->levels; i ++) {
        float distance = settings->distances[i];
        distance = isfinite(distance) && distance > 0.0f ? distance : 0.0f;
        out->distances[i] = previous = glm_max(distance, previous);
    }

    out->fade = isfinite(settings->fade) && out->levels ? glm_clamp(settings->fade, 0.0f, 0.5f)
        : 0.0f;
}

/** Add a view to the packet for every View whose camera is alive and has a Camera, in
 * render order: by View.order, then by creation. Remove HistoryReset from every View, which the
 * view in the packet carries as history_reset.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractViews(
    ecs_iter_t *it)
{
    box_render_packet_t *p = box_render_packet(it->world);
    int32_t i, count;
    while (ecs_iter_next(it)) {
        const View *views = ecs_field(it, View, 0);
        for (i = 0; i < it->count; i ++) {
            box_render_extract_view(it->world, p, it->entities[i], &views[i]);
            if (ecs_has_id(it->world, it->entities[i], HistoryReset)) {
                ecs_remove_id(it->stage, it->entities[i], HistoryReset);
            }
        }
    }

    count = ecs_vec_count(&p->views);
    if (count > 1) {
        qsort(ecs_vec_first(&p->views), (size_t)count, sizeof(box_render_view_t),
            box_render_view_compare);
    }

    box_render_debug_bvh(it->world, p);
}

/** Take the Wind of the frame into the packet, before the extracts that read it: a packet
 * acquired earlier in the frame was acquired before the Wind advanced.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractWind(
    ecs_iter_t *it)
{
    box_render_packet_t *p = box_render_packet(it->world);
    box_render_wind_frame(it->world, p->origin, &p->wind);
}

/** Hand the packet of the frame to the renderer and publish the ring counters.
 *
 * @param it The iterator of the system
 */
static void BoxRenderSubmit(
    ecs_iter_t *it)
{
    box_render_ring_t *ring = box_render_get_ring(it->world);
    RenderStatus *status = ecs_singleton_get_mut(it->world, RenderStatus);
    box_render_packet(it->world);
    box_render_ring_submit(ring);
    if (status) {
        box_render_ring_status(ring, status);
    }
}

/** Write the CullStatus of the views whose counters the GPU backend read back.
 *
 * A status older than the frame a view's CullStatus already has is dropped: copies finish in
 * any order and a take empties the backend's list between two of them.
 *
 * @param it The iterator of the system, its ctx a vector of box_render_cull_status_t
 */
static void BoxRenderCullStatus(
    ecs_iter_t *it)
{
    ecs_vec_t *statuses = it->ctx;
    int32_t i;
    if (!box_render_gpu_cull_status(it->world, statuses)) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(statuses); i ++) {
        const box_render_cull_status_t *st = ecs_vec_get_t(
            statuses, box_render_cull_status_t, i);
        const CullStatus *cur = ecs_is_alive(it->world, st->view)
            ? ecs_get(it->world, st->view, CullStatus) : NULL;
        if (ecs_is_alive(it->world, st->view) && ecs_has(it->world, st->view, View) &&
            (!cur || cur->frame <= st->status.frame))
        {
            ecs_set_ptr(it->stage, st->view, CullStatus, &st->status);
        }
    }

done:
    return;
}

/** Free the vector of the status system.
 *
 * @param ctx The vector
 */
static void box_render_cull_status_free(
    void *ctx)
{
    ecs_vec_t *statuses = ctx;
    ecs_vec_fini_t(NULL, statuses, box_render_cull_status_t);
    ecs_os_free(statuses);
}

void BoxRenderImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxRender);
    ECS_IMPORT(world, BoxTask);
    ECS_IMPORT(world, BoxTransform);
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxCamera);
    ECS_IMPORT(world, BoxView);
    ECS_IMPORT(world, BoxMaterial);
    ECS_IMPORT(world, BoxTerrain);
    ECS_IMPORT(world, BoxLight);
    ECS_IMPORT(world, BoxEffects);
    ECS_IMPORT(world, BoxText);
    ECS_IMPORT(world, BoxLayout);
    ECS_IMPORT(world, BoxTransition);
    ECS_IMPORT(world, BoxAnimation);

    ecs_set_name_prefix(world, "Render");
    ECS_META_COMPONENT(world, RenderSettings);
    ECS_META_COMPONENT(world, RenderStatus);
    ECS_COMPONENT_DEFINE(world, RenderRing);
    ecs_set_name_prefix(world, NULL);
    ECS_META_COMPONENT(world, CullStatus);
    ECS_META_COMPONENT(world, DrawRange);
    ecs_add_pair(world, ecs_id(DrawRange), EcsOnInstantiate, EcsInherit);
    ECS_META_COMPONENT(world, Impostor);
    ECS_META_COMPONENT(world, ImpostorStatus);
    ECS_META_COMPONENT(world, ImpostorBudget);
    ECS_META_COMPONENT(world, ImpostorChannel);

    box_state_hooks(world, RenderRing, box_render_ring_release);

    RenderExtract = ecs_entity(world, { .name = "Extract" });
    ecs_add_id(world, RenderExtract, EcsPhase);
    ecs_add_pair(world, RenderExtract, EcsDependsOn, EcsOnStore);
    ecs_id(RenderExtract) = RenderExtract;

    RenderSubmit = ecs_entity(world, { .name = "Submit" });
    ecs_add_id(world, RenderSubmit, EcsPhase);
    ecs_add_pair(world, RenderSubmit, EcsDependsOn, RenderExtract);
    ecs_id(RenderSubmit) = RenderSubmit;

    ecs_singleton_set(world, RenderRing, { .ring = box_render_ring_new() });
    box_render_origin_import(world);
    ecs_singleton_set(world, RenderStatus, {0});
    ecs_atfini(world, box_render_fini, NULL);

    ecs_entity_t extract = ecs_entity(world, { .name = "extract" });
    ecs_add_id(world, extract, EcsModule);
    ecs_entity_t dynamic = ecs_entity(world, { .name = "dynamic" });
    ecs_add_id(world, dynamic, EcsModule);

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "SettingsOnSet" }),
        .query.terms = {{ .id = ecs_id(RenderSettings) }},
        .events = { EcsOnSet },
        .callback = BoxRenderSettingsOnSet
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.Wind" }),
        .phase = RenderExtract,
        .callback = BoxRenderExtractWind
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.Views" }),
        .phase = RenderExtract,
        .query.terms = {{ .id = ecs_id(View), .inout = EcsIn }},
        .run = BoxRenderExtractViews
    });

    box_render_transitions_init(world);
    box_render_captures_init(world);
    box_render_impostors_init(world);
    box_render_textures_init(world);
    box_render_texture_previews_init(world);
    box_render_texture_readbacks_init(world);
    box_render_draws_init(world);
    box_render_transitions_slots_init(world);
    box_render_atmosphere_init(world);
    box_render_particles_init(world);
    box_render_lights_init(world);
    box_render_fog_init(world);
    box_render_stars_init(world);
    box_render_planar_init(world);
    box_render_water_ripples_init(world);
    box_render_water_spectrum_init(world);
    box_render_terrain_init(world);
    box_render_bake_init(world);
    box_render_reflect_init(world);
    box_render_shadows_init(world);

    ecs_vec_t *statuses = ecs_os_calloc_t(ecs_vec_t);
    ecs_vec_init_t(NULL, statuses, box_render_cull_status_t, 0);
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "CullStatuses" }),
        .phase = EcsOnLoad,
        .run = BoxRenderCullStatus,
        .ctx = statuses,
        .ctx_free = box_render_cull_status_free
    });

    box_render_effects_init(world);
    box_render_atmosphere_views_init(world);
    box_render_environment_init(world);
    box_render_environment_image_init(world);
    box_render_atmosphere_environment_init(world);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "SubmitPacket" }),
        .phase = RenderSubmit,
        .run = BoxRenderSubmit
    });

    ecs_singleton_set(world, RenderSettings, {
        .in_flight = BOX_RENDER_IN_FLIGHT,
        .main_thread = BOX_RENDER_MAIN_THREAD
    });
}
