/**
 * @file render/environment.c
 * @brief Keeps the cubemaps of the environment sources and gives the lit views their environment.
 *
 * A source entity has Environment; the cubemap is a BOX_RENDER_ENVIRONMENT resource created on
 * demand by box_render_environment_handle, which views and sources call during RenderExtract.
 */

#include "environment.h"
#include "portal_marks.h"

#include "render_test.h"

/** First handle of the cubemaps of environments */
#define BOX_ENV_HANDLE_FIRST (1)

/** Smallest valid Environment.resolution */
#define BOX_ENV_RESOLUTION_MIN (8)

/** Largest valid Environment.resolution */
#define BOX_ENV_RESOLUTION_MAX (1024)

/** EnvironmentStatus.error of an invalid resolution */
#define BOX_ENV_RESOLUTION_ERROR "resolution must be a power of two from 8 to 1024"

/** Private component with the cubemap of an environment source, added with Environment */
typedef struct RenderEnvironmentSource {
    uint32_t handle;        /**< Handle of the BOX_RENDER_ENVIRONMENT, 0 before it is assigned */
    bool created;           /**< The backend of generation has the cubemap */
    int32_t generation;     /**< Generation of the packets created and the versions are of */
    int32_t resolution;     /**< Resolution the cubemap was created with */
    uint32_t filter;        /**< Filter the cubemap was created or updated with */
    int32_t content;        /**< Version the cubemap holds, 0 when it is empty */
    int32_t captured;       /**< Version of the last send that did more than move, 0 when the
                             *   cubemap is empty */
    char *error;            /**< Why the source has no content, NULL for none */
} RenderEnvironmentSource;

static ECS_COMPONENT_DECLARE(RenderEnvironmentSource);

/** A cubemap whose source went away, destroyed and its handle released by the next extract */
typedef struct box_env_released_t {
    uint32_t handle;        /**< Handle of the cubemap */
    int32_t generation;     /**< Generation of the packets the backend had it in, 0 when it
                             *   never had it */
} box_env_released_t;

/** Main thread state of the environment extract */
typedef struct box_render_env_t {
    ecs_query_t *environments;  /**< Environment and EnvironmentStatus */
    box_render_handles_t handles; /**< Cubemap handles */
    ecs_vec_t released;         /**< box_env_released_t, cubemaps of removed sources */
    int32_t generation;         /**< Generation of the packet being built */
} box_render_env_t;

/** Singleton that owns the state of the environment extract */
typedef struct RenderEnvironments {
    box_render_env_t *state; /**< The state */
} RenderEnvironments;

static ECS_COMPONENT_DECLARE(RenderEnvironments);

/** Get the state of the environment extract of a world.
 *
 * @param world The world
 * @return The state, NULL without the extract
 */
static box_render_env_t* box_env_state(
    const ecs_world_t *world)
{
    return box_state(world, RenderEnvironments);
}

/** Free the errors of sources.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti Type info
 */
static void box_env_source_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    RenderEnvironmentSource *s = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_os_free(s[i].error);
    }
}

/** Hand sources over to the destination, which leaves the sources empty.
 *
 * @param dst_ptr The destination values
 * @param src_ptr The source values
 * @param count Number of values
 * @param ti Type info
 */
static void box_env_source_move(
    void *dst_ptr,
    void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    RenderEnvironmentSource *dst = dst_ptr, *src = src_ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        if (&dst[i] != &src[i]) {
            ecs_os_free(dst[i].error);
            dst[i] = src[i];
            ecs_os_memset_t(&src[i], 0, RenderEnvironmentSource);
        }
    }
}

/** Give the copy of a source an empty cubemap of its own, as the cubemap and its handle belong
 * to the entity the source was copied from.
 *
 * @param dst_ptr The destination values
 * @param src_ptr The source values
 * @param count Number of values
 * @param ti Type info
 */
static void box_env_source_copy(
    void *dst_ptr,
    const void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    RenderEnvironmentSource *dst = dst_ptr;
    int32_t i;
    (void)src_ptr;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_os_free(dst[i].error);
        ecs_os_memset_t(&dst[i], 0, RenderEnvironmentSource);
    }
}

/** Hand the cubemaps of the sources that lose their record to the next extract, which destroys
 * them and releases their handles.
 *
 * @param it The iterator of the hook
 */
static void box_env_source_on_remove(
    ecs_iter_t *it)
{
    box_render_env_t *state = box_env_state(it->world);
    const RenderEnvironmentSource *s = ecs_field(it, RenderEnvironmentSource, 0);
    int32_t i;
    for (i = 0; state && !ecs_is_fini(it->world) && i < it->count; i ++) {
        if (s[i].handle) {
            box_env_released_t *r = ecs_vec_append_t(NULL, &state->released,
                box_env_released_t);
            r->handle = s[i].handle;
            r->generation = s[i].created ? s[i].generation : 0;
        }
    }
}

/** Get the record of a source as of the packet being built: a record of an older backend has
 * no cubemap and no content.
 *
 * @param state The state
 * @param s The record, NULL for none
 * @return The record
 */
static RenderEnvironmentSource* box_env_current(
    const box_render_env_t *state,
    RenderEnvironmentSource *s)
{
    if (s && s->generation != state->generation) {
        s->generation = state->generation;
        s->created = false;
        s->content = 0;
        s->captured = 0;
    }

    return s;
}

/** Find the record of a source, without changing it.
 *
 * @param world The world
 * @param state The state
 * @param e The entity
 * @return The record when the backend of the packet being built has its cubemap, else NULL
 */
static const RenderEnvironmentSource* box_env_created(
    const ecs_world_t *world,
    const box_render_env_t *state,
    ecs_entity_t e)
{
    const RenderEnvironmentSource *s = state && e && ecs_is_alive(world, e)
        ? ecs_get(world, e, RenderEnvironmentSource)
        : NULL;

    return s && s->created && s->generation == state->generation ? s : NULL;
}

/** Get the record of a source, added when the entity got Environment before the module was
 * imported; such a record lands at the end of a deferred extract.
 *
 * @param world The world or a stage
 * @param state The state
 * @param e The entity
 * @return The record, NULL until it lands
 */
static RenderEnvironmentSource* box_env_ensure(
    ecs_world_t *world,
    const box_render_env_t *state,
    ecs_entity_t e)
{
    RenderEnvironmentSource *s = ecs_get_mut(world, e, RenderEnvironmentSource);
    if (!s) {
        ecs_ensure(world, e, RenderEnvironmentSource);
        s = ecs_get_mut(world, e, RenderEnvironmentSource);
    }

    return box_env_current(state, s);
}

/** Check whether a resolution is a power of two from 8 to 1024.
 *
 * @param resolution The resolution
 * @return Whether a cubemap can be created with it
 */
static bool box_env_valid(
    int32_t resolution)
{
    return resolution >= BOX_ENV_RESOLUTION_MIN && resolution <= BOX_ENV_RESOLUTION_MAX &&
        !(resolution & (resolution - 1));
}

/** Destroy the cubemaps of the removed sources the backend has and release their handles.
 *
 * @param world The world
 * @param state The state
 */
static void box_env_release_removed(
    ecs_world_t *world,
    box_render_env_t *state)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&state->released); i ++) {
        const box_env_released_t *r = ecs_vec_get_t(&state->released, box_env_released_t, i);
        if (r->generation && r->generation == state->generation) {
            box_render_packet_resource(box_render_packet(world), BOX_RENDER_ENVIRONMENT,
                BOX_RENDER_DESTROY, r->handle, 0);
        }

        box_render_handles_release(&state->handles, r->handle);
    }

    ecs_vec_clear(&state->released);
}

/** Destroy the cubemap of a source on the backend and release its handle.
 *
 * @param world The world
 * @param state The state
 * @param env The record
 */
static void box_env_release(
    ecs_world_t *world,
    box_render_env_t *state,
    RenderEnvironmentSource *env)
{
    if (env->created) {
        box_render_packet_resource(box_render_packet(world), BOX_RENDER_ENVIRONMENT,
            BOX_RENDER_DESTROY, env->handle, 0);
    }

    if (env->handle) {
        box_render_handles_release(&state->handles, env->handle);
    }

    env->handle = 0;
    env->created = false;
    env->content = 0;
    env->captured = 0;
}

/** Write EnvironmentStatus.error when it differs from what the status holds.
 *
 * @param world The world
 * @param e The entity
 * @param error The error, NULL for none
 */
static void box_env_status_error(
    ecs_world_t *world,
    ecs_entity_t e,
    const char *error)
{
    EnvironmentStatus *status = ecs_get_mut(world, e, EnvironmentStatus);
    bool same = status && (status->error == error ||
        (status->error && error && !ecs_os_strcmp(status->error, error)));
    if (!status || same) {
        goto done;
    }

    ecs_os_free(status->error);
    status->error = error ? ecs_os_strdup(error) : NULL;
    ecs_modified(world, e, EnvironmentStatus);
done:
    return;
}

/** Visit every Environment: write its error and destroy the cubemap of an invalid resolution.
 *
 * @param world The world
 * @param state The state
 */
static void box_env_collect(
    ecs_world_t *world,
    box_render_env_t *state)
{
    ecs_iter_t it = ecs_query_iter(world, state->environments);
    while (ecs_query_next(&it)) {
        const Environment *values = ecs_field(&it, Environment, 0);
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            RenderEnvironmentSource *env = box_env_current(state,
                ecs_get_mut(world, it.entities[i], RenderEnvironmentSource));
            bool valid = box_env_valid(values[i].resolution);
            const char *error = valid ? (env ? env->error : NULL) : BOX_ENV_RESOLUTION_ERROR;
            if (env && !valid) {
                box_env_release(world, state, env);
            }

            box_env_status_error(world, it.entities[i], error);
        }
    }
}

/** Give a view of the packet the environment of its LightSettings, when it is lit.
 *
 * @param world The world
 * @param p The packet, records that it runs the environment shader for a background
 * @param v The view
 */
static void box_env_view(
    ecs_world_t *world,
    box_render_packet_t *p,
    box_render_view_t *v)
{
    const EnvironmentSettings *settings = &v->light_settings.environment;
    ecs_os_memset_t(&v->environment, 0, box_render_view_env_t);
    if (!v->view || !v->light_settings.enabled || !settings->source ||
        !ecs_is_alive(world, settings->source))
    {
        goto done;
    }

    v->environment.handle = box_render_environment_handle(world, settings->source);
    if (v->environment.handle) {
        v->environment.intensity = settings->intensity;
        v->environment.yaw = settings->yaw;
        v->environment.background = settings->background && box_render_portal_outdoors(v);
        if (settings->background) {
            box_render_packet_use(p, BOX_RENDER_SHADER_ENVIRONMENT);
        }
    }

done:
    return;
}

/** Keep the cubemaps of the environment sources and give the views their environment.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractEnvironment(
    ecs_iter_t *it)
{
    box_render_env_t *state = it->ctx;
    ecs_world_t *world = it->world;
    box_render_packet_t *p = box_render_packet(world);
    int32_t i;
    state->generation = p->generation;
    box_env_release_removed(world, state);
    box_env_collect(world, state);
    for (i = 0; i < ecs_vec_count(&p->views); i ++) {
        box_env_view(world, p, ecs_vec_get_t(&p->views, box_render_view_t, i));
    }
}

/** Free the state of the environment extract.
 *
 * @param ctx The state
 */
static void box_env_free(
    void *ctx)
{
    box_render_env_t *state = ctx;
    box_render_handles_fini(&state->handles);
    ecs_vec_fini_t(NULL, &state->released, box_env_released_t);
    ecs_os_free(state);
}

void box_render_environment_init(
    ecs_world_t *world)
{
    box_render_env_t *state = ecs_os_calloc_t(box_render_env_t);
    box_render_handles_init(&state->handles, BOX_ENV_HANDLE_FIRST);
    ecs_vec_init_t(NULL, &state->released, box_env_released_t, 0);
    state->environments = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Environments" }),
        .terms = {
            { .id = ecs_id(Environment), .inout = EcsIn },
            { .id = ecs_id(EnvironmentStatus), .inout = EcsInOutNone }
        },
        .cache_kind = EcsQueryCacheAuto
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.Environment" }),
        .phase = RenderExtract,
        .run = BoxRenderExtractEnvironment,
        .ctx = state
    });
    ECS_COMPONENT_DEFINE(world, RenderEnvironments);
    box_state_hooks(world, RenderEnvironments, box_env_free);
    ecs_singleton_set(world, RenderEnvironments, { state });
    ECS_COMPONENT_DEFINE(world, RenderEnvironmentSource);
    ecs_set_hooks(world, RenderEnvironmentSource, {
        .ctor = flecs_default_ctor,
        .dtor = box_env_source_dtor,
        .move = box_env_source_move,
        .copy = box_env_source_copy,
        .on_remove = box_env_source_on_remove
    });
    ecs_add_pair(world, ecs_id(RenderEnvironmentSource), EcsOnInstantiate, EcsDontInherit);
    box_types_status(world, ecs_id(Environment), ecs_id(RenderEnvironmentSource));
}

uint32_t box_render_environment_handle(
    ecs_world_t *world,
    ecs_entity_t e)
{
    box_render_env_t *state = box_env_state(world);
    const Environment *value = state && e && ecs_is_alive(world, e)
        ? ecs_get(world, e, Environment)
        : NULL;
    uint32_t result = 0;
    if (!value || !box_env_valid(value->resolution)) {
        goto done;
    }

    state->generation = box_render_packet(world)->generation;
    RenderEnvironmentSource *env = box_env_ensure(world, state, e);
    if (!env) {
        goto done;
    }

    if (!env->handle) {
        env->handle = box_render_handles_take(&state->handles);
    }

    bool create = !env->created || env->resolution != value->resolution;
    if (create || env->filter != (uint32_t)value->filter) {
        box_render_environment_desc_t *desc = box_render_packet_resource(
            box_render_packet(world), BOX_RENDER_ENVIRONMENT,
            create ? BOX_RENDER_CREATE : BOX_RENDER_UPDATE, env->handle,
            sizeof(box_render_environment_desc_t));
        desc->resolution = (uint32_t)value->resolution;
        desc->filter = (uint32_t)value->filter;
        env->created = true;
        env->resolution = value->resolution;
        env->filter = (uint32_t)value->filter;
        env->content = create ? 0 : env->content;
        env->captured = create ? 0 : env->captured;
    }

    result = env->handle;
done:
    return result;
}

uint32_t box_render_environment_find(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const RenderEnvironmentSource *env = box_env_created(world, box_env_state(world), e);

    return env ? env->handle : 0;
}

int32_t box_render_environment_content(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const RenderEnvironmentSource *env = box_env_created(world, box_env_state(world), e);

    return env ? env->content : 0;
}

/** Record that a source sends new content into its cubemap in the packet of this frame.
 *
 * @param world The world
 * @param e Entity with Environment
 * @param moved Whether the content only moved, so the captured version stays
 * @return The new version
 */
static int32_t box_env_sent(
    ecs_world_t *world,
    ecs_entity_t e,
    bool moved)
{
    box_render_env_t *state = box_env_state(world);
    RenderEnvironmentSource *env = state
        ? box_env_current(state, ecs_get_mut(world, e, RenderEnvironmentSource))
        : NULL;
    EnvironmentStatus *status = ecs_get_mut(world, e, EnvironmentStatus);
    int32_t result = 0;
    if (!status) {
        goto done;
    }

    result = ++ status->version;
    ecs_modified(world, e, EnvironmentStatus);
    if (env) {
        env->content = result;
        if (!moved || !env->captured) {
            env->captured = result;
        }
    }

done:
    return result;
}

int32_t box_render_environment_sent(
    ecs_world_t *world,
    ecs_entity_t e)
{
    return box_env_sent(world, e, false);
}

int32_t box_render_environment_sent_moved(
    ecs_world_t *world,
    ecs_entity_t e)
{
    return box_env_sent(world, e, true);
}

int32_t box_render_environment_captured(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const RenderEnvironmentSource *env = box_env_created(world, box_env_state(world), e);

    return env && env->content ? env->captured : 0;
}

void box_render_environment_error(
    ecs_world_t *world,
    ecs_entity_t e,
    const char *error)
{
    box_render_env_t *state = box_env_state(world);
    if (!state || !ecs_is_alive(world, e) || !ecs_has(world, e, Environment)) {
        goto done;
    }

    RenderEnvironmentSource *env = box_env_ensure(world, state, e);
    if (!env) {
        goto done;
    }

    ecs_os_free(env->error);
    env->error = error ? ecs_os_strdup(error) : NULL;
    const Environment *value = ecs_get(world, e, Environment);
    if (box_env_valid(value->resolution)) {
        box_env_status_error(world, e, error);
    }

done:
    return;
}
