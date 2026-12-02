/**
 * @file render/shader.c
 * @brief Registers the box.shader module and sends preprocessed Shader code to the renderer.
 *
 * Shaders are preprocessed in RenderExtract when they were set or the file watch of box.app
 * found a change of a file they read, and their code goes into the packet; the backend compiles
 * it on the thread that renders.
 *
 * The extract only looks at the shaders in its list: the ones to preprocess or send, and the
 * engine shaders that wait for a packet that uses them.
 */

#define BOX_SHADER_IMPL
#include "preprocess.h"
#include "environment.h"
#include <stdio.h>

/** Engine side of a Shader: its handle, files and the code the backend last received */
typedef struct box_shader_t {
    ecs_entity_t entity;    /**< Entity with the Shader component */
    uint32_t handle;        /**< Handle of the shader in the backend */
    bool builtin;           /**< Engine shader, only sent to the webgpu backend */
    bool on_demand;         /**< Engine shader sent once a batch of the packet uses it */
    bool dirty;             /**< Preprocess before the next send */
    bool sent;              /**< The backend received code under the handle */
    bool pending;           /**< The code changed since the backend received it */
    int32_t awaited;        /**< Revision the GPU backend compiles whose outcome did not arrive,
                             *   0 for none */
    int32_t revision;       /**< Times preprocessing produced new code */
    char *code;             /**< Last code that preprocessed without error */
    char *gpu_error;        /**< Error of the newest GPU outcome, NULL when it compiled */
    bool prep_failed;       /**< The last preprocessing failed */
    char *label;            /**< Path the code was read from, the label of the module */
    ecs_vec_t sources;      /**< char*, files the lines of the code come from */
    ecs_vec_t lines;        /**< box_shader_loc_t, source position of every line of the code */
    bool listed;            /**< The shader is in the list the extract looks at */
} box_shader_t;

/** What the batches of a packet draw with, gathered in one pass for the shaders sent on demand */
typedef struct box_shader_batches_t {
    bool scanned;           /**< The batches were looked at */
    uint64_t pipelines;     /**< Bit h: a batch draws with the engine shader of handle h */
    uint64_t layers;        /**< Bit h: a batch with texture layers draws with a shader whose
                             *   layers module has handle h */
    bool meshes;            /**< A batch draws with a mesh shader */
    bool transmissive;      /**< A batch is transmissive */
} box_shader_batches_t;

/** State of the box.shader module shared by its observers and its extract system */
typedef struct box_shader_state_t {
    ecs_map_t shaders;          /**< Entity to box_shader_t */
    ecs_vec_t destroyed;        /**< uint32_t, handles of removed shaders the backend has */
    uint32_t last_handle;       /**< Last handle given to an application shader */
    int32_t generation;         /**< Generation of the packets the state was sent with */
    int32_t watch;              /**< Kind of the shaders in the file watch */
    bool task;                  /**< The compiles in flight are reported, false while there are
                                 *   none */
    int32_t sent;               /**< Modules sent to the GPU backend to compile */
    int32_t arrived;            /**< Outcomes of awaited modules that arrived */
    int32_t sent_base;          /**< sent before the modules of the report */
    int32_t arrived_base;       /**< arrived when the report started */
    int32_t pipelines_base;     /**< Pipelines the backend had created when the report started */
    ecs_vec_t active;           /**< box_shader_t*, the shaders the extract looks at: the ones to
                                 *   preprocess or send and the ones that wait for a packet that
                                 *   uses them */
    int32_t waiting;            /**< Shaders whose awaited is set */
} box_shader_state_t;

/** Singleton that owns the state of the box.shader module */
typedef struct RenderShaders {
    box_shader_state_t *state; /**< The state */
} RenderShaders;

ECS_COMPONENT_DECLARE(Shader);
ECS_COMPONENT_DECLARE(ShaderStatus);
static ECS_COMPONENT_DECLARE(RenderShaders);

/** Free the strings of Shader components.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_shader_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    Shader *s = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_os_free(s[i].path);
        ecs_os_free(s[i].defines);
    }
}

/** Copy Shader components with their own strings.
 *
 * @param dst The destination components
 * @param src The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_shader_copy(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    Shader *d = dst;
    const Shader *s = src;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        char *path = ecs_os_strdup(s[i].path);
        char *defines = ecs_os_strdup(s[i].defines);
        ecs_os_free(d[i].path);
        ecs_os_free(d[i].defines);
        d[i].path = path;
        d[i].defines = defines;
    }
}

/** Move the strings of Shader components.
 *
 * @param dst The destination components
 * @param src The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_shader_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    Shader *d = dst;
    Shader *s = src;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        if (d[i].path != s[i].path) {
            ecs_os_free(d[i].path);
        }

        if (d[i].defines != s[i].defines) {
            ecs_os_free(d[i].defines);
        }

        d[i] = s[i];
        s[i].path = NULL;
        s[i].defines = NULL;
    }
}

/** Free the error of ShaderStatus components.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_shader_status_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    ShaderStatus *s = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_os_free(s[i].error);
    }
}

/** Copy ShaderStatus components with their own error.
 *
 * @param dst The destination components
 * @param src The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_shader_status_copy(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    ShaderStatus *d = dst;
    const ShaderStatus *s = src;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        char *error = ecs_os_strdup(s[i].error);
        ecs_os_free(d[i].error);
        d[i] = s[i];
        d[i].error = error;
    }
}

/** Move the error of ShaderStatus components.
 *
 * @param dst The destination components
 * @param src The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_shader_status_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    ShaderStatus *d = dst;
    ShaderStatus *s = src;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        if (d[i].error != s[i].error) {
            ecs_os_free(d[i].error);
        }

        d[i] = s[i];
        s[i].error = NULL;
    }
}

/** Free the line table of a shader.
 *
 * @param sources The source files
 * @param lines The source positions
 */
static void box_shader_lines_fini(
    ecs_vec_t *sources,
    ecs_vec_t *lines)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(sources); i ++) {
        ecs_os_free(*ecs_vec_get_t(sources, char*, i));
    }

    ecs_vec_fini_t(NULL, sources, char*);
    ecs_vec_fini_t(NULL, lines, box_shader_loc_t);
}

/** Free the engine side of a shader.
 *
 * @param s The shader
 */
static void box_shader_free(
    box_shader_t *s)
{
    box_shader_lines_fini(&s->sources, &s->lines);
    ecs_os_free(s->code);
    ecs_os_free(s->label);
    ecs_os_free(s->gpu_error);
    ecs_os_free(s);
}

/** Free the module state.
 *
 * @param ctx The module state
 */
static void box_shader_state_free(
    void *ctx)
{
    box_shader_state_t *state = ctx;
    ecs_map_iter_t it = ecs_map_iter(&state->shaders);
    while (ecs_map_next(&it)) {
        box_shader_free(ecs_map_ptr(&it));
    }

    ecs_map_fini(&state->shaders);
    ecs_vec_fini_t(NULL, &state->destroyed, uint32_t);
    ecs_vec_fini_t(NULL, &state->active, box_shader_t*);
    ecs_os_free(state);
}

/** Put a shader in the list the extract looks at.
 *
 * @param state The module state
 * @param s The shader
 */
static void box_shader_list(
    box_shader_state_t *state,
    box_shader_t *s)
{
    if (!s->listed) {
        s->listed = true;
        *ecs_vec_append_t(NULL, &state->active, box_shader_t*) = s;
    }
}

/** Get the engine side of a shader, creating it on first use.
 *
 * @param state The module state
 * @param entity The entity with the Shader
 * @param handle Handle of an engine shader, 0 to give it the next application handle
 * @return The engine side
 */
static box_shader_t* box_shader_ensure(
    box_shader_state_t *state,
    ecs_entity_t entity,
    uint32_t handle)
{
    box_shader_t *result = ecs_map_get_deref(&state->shaders, box_shader_t, entity);
    if (result) {
        goto done;
    }

    result = ecs_os_calloc_t(box_shader_t);
    result->entity = entity;
    result->handle = handle ? handle : ++ state->last_handle;
    ecs_vec_init_t(NULL, &result->sources, char*, 0);
    ecs_vec_init_t(NULL, &result->lines, box_shader_loc_t, 0);
    ecs_map_insert_ptr(&state->shaders, entity, result);
    box_shader_list(state, result);
done:
    return result;
}

/** Watch the files a preprocessing read, and the missing files it looked for, instead of the
 * files of the previous one.
 *
 * @param world The world or a stage
 * @param state The module state
 * @param s The shader
 * @param files The box_shader_file_t of the preprocessing
 */
static void box_shader_watch(
    ecs_world_t *world,
    box_shader_state_t *state,
    box_shader_t *s,
    ecs_vec_t *files)
{
    int32_t i;
    box_shader_file_t *f = ecs_vec_first(files);
    box_file_watch_clear(world, state->watch, s->entity);
    for (i = 0; i < ecs_vec_count(files); i ++) {
        box_file_watch_add(world, state->watch, s->entity, f[i].path, &f[i].stamp);
    }
}

/** Preprocess a shader and publish the outcome in its ShaderStatus.
 *
 * @param world The world or a stage
 * @param state The module state
 * @param s The shader
 */
static void box_shader_compile(
    ecs_world_t *world,
    box_shader_state_t *state,
    box_shader_t *s)
{
    const Shader *shader = ecs_get(world, s->entity, Shader);
    box_shader_output_t out;
    s->dirty = false;
    if (!shader) {
        goto done;
    }

    box_shader_preprocess(&(box_shader_desc_t){
        .path = shader->path,
        .defines = shader->defines
    }, &out);
    box_shader_watch(world, state, s, &out.files);
    if (out.code) {
        box_shader_lines_fini(&s->sources, &s->lines);
        s->sources = out.sources;
        s->lines = out.lines;
        ecs_vec_init_t(NULL, &out.sources, char*, 0);
        ecs_vec_init_t(NULL, &out.lines, box_shader_loc_t, 0);
    }

    if (out.code && (!s->code || strcmp(s->code, out.code))) {
        ecs_os_free(s->code);
        ecs_os_free(s->label);
        s->code = out.code;
        s->label = ecs_os_strdup(shader->path);
        out.code = NULL;
        s->pending = true;
        s->revision ++;
    }

    if (out.error) {
        ecs_err("%s", out.error);
    }

    s->prep_failed = out.error != NULL;
    char *error = out.error ? out.error : s->gpu_error;
    ecs_set(world, s->entity, ShaderStatus, {
        .revision = s->revision,
        .ok = error == NULL,
        .error = error
    });

    box_shader_output_fini(&out);
done:
    return;
}

/** Append the code of a shader to the packet of the frame.
 *
 * @param world The world or a stage
 * @param s The shader
 */
static void box_shader_send(
    ecs_world_t *world,
    box_shader_t *s)
{
    box_render_packet_t *p = box_render_packet(world);
    uint32_t code_size = (uint32_t)ecs_os_strlen(s->code) + 1;
    uint32_t label_size = (uint32_t)ecs_os_strlen(s->label) + 1;
    box_render_shader_desc_t *desc = box_render_packet_resource(p, BOX_RENDER_SHADER,
        s->sent ? BOX_RENDER_UPDATE : BOX_RENDER_CREATE, s->handle,
        (uint32_t)sizeof(box_render_shader_desc_t) + code_size + label_size);
    if (desc) {
        char *code = (char*)(desc + 1);
        desc->code_size = code_size;
        desc->label_size = label_size;
        desc->revision = s->revision;
        ecs_os_memcpy(code, s->code, code_size);
        ecs_os_memcpy(code + code_size, s->label, label_size);
    }

    s->sent = true;
    s->pending = false;
}

/** Send every shader again when the world renders with another backend.
 *
 * @param state The module state
 * @param generation Generation of the packet being built
 */
static void box_shader_backend(
    box_shader_state_t *state,
    int32_t generation)
{
    if (generation == state->generation) {
        goto done;
    }

    ecs_map_iter_t it = ecs_map_iter(&state->shaders);
    while (ecs_map_next(&it)) {
        box_shader_t *s = ecs_map_ptr(&it);
        s->sent = false;
        s->awaited = 0;
        box_shader_list(state, s);
    }

    state->waiting = 0;
    ecs_vec_clear(&state->destroyed);
    state->generation = generation;
done:
    return;
}

/** Mark a shader whose file changed for preprocessing, called by the file watch.
 *
 * @param world The world
 * @param ctx The module state
 * @param owner The shader entity
 */
static void box_shader_changed(
    ecs_world_t *world,
    void *ctx,
    ecs_entity_t owner)
{
    box_shader_state_t *state = ctx;
    box_shader_t *s = ecs_map_get_deref(&state->shaders, box_shader_t, owner);
    (void)world;
    if (s) {
        s->dirty = true;
        box_shader_list(state, s);
    }
}

/** Check whether a batch of a packet draws with a shader, looking at the batches once per
 * packet for every shader that asks.
 *
 * @param p The packet
 * @param handle Handle of the shader
 * @param use What the batches of the packet draw with, gathered on first use
 * @return Whether a batch uses the shader, see box_shader_used
 */
static bool box_shader_batches_use(
    const box_render_packet_t *p,
    uint32_t handle,
    box_shader_batches_t *use)
{
    bool meshes = handle == BOX_RENDER_SHADER_CLUSTER ||
        handle == BOX_RENDER_SHADER_SHADOW || handle == BOX_RENDER_SHADER_SHADOW_CLIP ||
        handle == BOX_RENDER_SHADER_CULL;
    bool result = false;
    int32_t i;
    if (handle >= 64) {
        for (i = 0; i < ecs_vec_count(&p->batches) && !result; i ++) {
            result = ecs_vec_get_t(&p->batches, box_render_batch_t, i)->pipeline == handle;
        }

        goto done;
    }

    if (!use->scanned) {
        use->scanned = true;
        for (i = 0; i < ecs_vec_count(&p->batches); i ++) {
            const box_render_batch_t *b = ecs_vec_get_t(&p->batches, box_render_batch_t, i);
            if (b->pipeline < 64) {
                use->pipelines |= 1ull << b->pipeline;
            }

            if (b->texture_layers) {
                use->layers |= 1ull << box_render_mesh_layers(b->pipeline);
            }

            use->meshes = use->meshes || box_render_is_mesh(b->pipeline);
            use->transmissive = use->transmissive || b->transmissive;
        }
    }

    result = (!meshes && ((use->pipelines >> handle) & 1)) ||
        (handle == BOX_RENDER_SHADER_CULL &&
            ((use->pipelines >> BOX_RENDER_SHADER_SHAPE2D) & 1)) ||
        (meshes && use->meshes) || ((use->layers >> handle) & 1) ||
        (handle == BOX_RENDER_SHADER_TRANSMISSION && use->transmissive);
done:
    return result;
}

/** Check whether a batch or a scatter of a packet runs a shader.
 *
 * @param p The packet
 * @param handle Handle of the shader
 * @param use What the batches of the packet draw with, gathered on first use
 * @return Whether a batch uses the shader as its pipeline, it scatters and runs a scatter, it
 * composes and places a mover page, or
 * it assigns lights to clusters or draws shadow casters (either variant of the shadow shader)
 * and a batch draws with a mesh shader,
 * or it culls and a batch draws with a mesh or the 2D shape shader, or an effect pass of a
 * view runs it, or it projects probe captures and the packet captures probes or reflections or
 * may process environments, or it builds atmosphere LUTs and the packet has an atmosphere, or
 * it converts environment images or draws environment backgrounds and the packet carries an
 * image or a view with a background, or it simulates or draws particles
 * and the packet has a particle pool, or it places or draws grass blades and the packet has a
 * Grass, or it blurs the opaque snapshot and a batch is
 * transmissive, or it lights fog volumes or assigns lights to clusters and a view of the
 * packet draws a fog volume, which reads the clusters for its point and spot lights, or it
 * raymarches planet atmosphere shells and a view of the packet draws one, or it steps the fields
 * of WaterRipples and the packet has one, or it evolves the spectra of WaterSpectrum and the
 * packet has one, or it draws star
 * fields and a view of the packet draws one, or it
 * draws the debug grid and a view of the packet has it enabled, or it draws the wireframe and
 * a view of the packet has one, or it draws the probe debug views and a view of the packet has
 * one enabled, or it draws the overdraw heat map and a view of the packet has it enabled, or it
 * draws the boxes of the spatial index trees and a view of the packet has some, or it draws frozen
 * cameras and a view of the packet shows one, or it
 * is the extended mesh shader and the scene of a view enables a material feature, or it is the
 * layers module of a mesh shader and the scene of a view enables Scene.texture_layers (and a
 * shading feature of the extended mesh shader for its one) or a batch draws with it, or it is the
 * shared code of the texture graph stages and the packet creates a texture graph
 */
static bool box_shader_used(
    const box_render_packet_t *p,
    uint32_t handle,
    box_shader_batches_t *use)
{
    bool result = handle == BOX_RENDER_SHADER_SCATTER && ecs_vec_count(&p->scatters);
    result = result || (handle == BOX_RENDER_SHADER_COMPOSE && ecs_vec_count(&p->composes));
    int32_t i;
    if (box_render_effects_use(p, handle)) {
        result = true;
    }

    if (handle == BOX_RENDER_SHADER_ATMOSPHERE && box_render_atmosphere_use(p)) {
        result = true;
    }

    if (handle == BOX_RENDER_SHADER_MESH_EXTENDED) {
        for (i = 0; i < ecs_vec_count(&p->views); i ++) {
            const box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
            if (v->scene_features & BOX_RENDER_FEATURE_MATERIALS) {
                result = true;
            }
        }
    }

    if (box_render_is_mesh_layers(handle)) {
        const uint32_t shading = BOX_RENDER_FEATURE_MATERIALS &
            ~(BOX_RENDER_FEATURE_TEXTURE_BLEND | BOX_RENDER_FEATURE_TRANSMISSION |
                BOX_RENDER_FEATURE_DISTORTION | BOX_RENDER_FEATURE_WATER);
        for (i = 0; i < ecs_vec_count(&p->views); i ++) {
            const box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
            uint32_t f = v->scene_features;
            if ((f & BOX_RENDER_FEATURE_TEXTURE_LAYERS) &&
                (handle == BOX_RENDER_SHADER_MESH_LAYERS || (f & shading)))
            {
                result = true;
            }
        }
    }

    if (handle == BOX_RENDER_SHADER_ENVIRONMENT && box_render_environment_use(p)) {
        result = true;
    }

    if (box_render_particles_use(p, handle)) {
        result = true;
    }

    if (box_render_grass_use(p, handle)) {
        result = true;
    }

    if (handle == BOX_RENDER_SHADER_PLANAR && ecs_vec_count(&p->planar_reflections)) {
        result = true;
    }

    if (handle == BOX_RENDER_SHADER_WATER_RIPPLES && ecs_vec_count(&p->water_ripples)) {
        result = true;
    }

    if (handle == BOX_RENDER_SHADER_WATER_SPECTRUM && ecs_vec_count(&p->water_spectra)) {
        result = true;
    }

    if (handle == BOX_RENDER_SHADER_IMPOSTOR && ecs_vec_count(&p->impostor_blits)) {
        result = true;
    }

    if (handle == BOX_RENDER_SHADER_PLANET_ATMOSPHERE &&
        ecs_vec_count(&p->planet_atmospheres))
    {
        result = true;
    }

    if (handle == BOX_RENDER_SHADER_STAR_FIELD && ecs_vec_count(&p->star_fields)) {
        result = true;
    }

    if ((handle == BOX_RENDER_SHADER_FOG_VOLUME || handle == BOX_RENDER_SHADER_CLUSTER) &&
        ecs_vec_count(&p->fog_volumes))
    {
        result = true;
    }

    if (handle == BOX_RENDER_SHADER_DEBUG_GRID) {
        for (i = 0; i < ecs_vec_count(&p->views); i ++) {
            if (ecs_vec_get_t(&p->views, box_render_view_t, i)->debug.grid.enabled) {
                result = true;
            }
        }
    }

    if (handle == BOX_RENDER_SHADER_DEBUG_WIRE) {
        for (i = 0; i < ecs_vec_count(&p->views); i ++) {
            if (ecs_vec_get_t(&p->views, box_render_view_t, i)->debug.wireframe !=
                WireframeOff)
            {
                result = true;
            }
        }
    }

    if (handle == BOX_RENDER_SHADER_DEBUG_OVERDRAW) {
        for (i = 0; i < ecs_vec_count(&p->views); i ++) {
            if (ecs_vec_get_t(&p->views, box_render_view_t, i)->debug.overdraw != OverdrawOff) {
                result = true;
            }
        }
    }

    if (handle == BOX_RENDER_SHADER_DEBUG_PROBES) {
        for (i = 0; i < ecs_vec_count(&p->views); i ++) {
            const ViewDebug *debug = &ecs_vec_get_t(&p->views, box_render_view_t, i)->debug;
            if (debug->light_probes || debug->reflection_probes) {
                result = true;
            }
        }
    }

    if (handle == BOX_RENDER_SHADER_DEBUG_BVH) {
        for (i = 0; i < ecs_vec_count(&p->views); i ++) {
            if (ecs_vec_get_t(&p->views, box_render_view_t, i)->debug_box_count) {
                result = true;
            }
        }
    }

    if (handle == BOX_RENDER_SHADER_DEBUG_FRUSTUM) {
        for (i = 0; i < ecs_vec_count(&p->views); i ++) {
            const box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
            if (v->freeze.enabled || v->debug.cascades) {
                result = true;
            }
        }
    }

    if (handle == BOX_RENDER_SHADER_DEBUG_CASCADES) {
        for (i = 0; i < ecs_vec_count(&p->views); i ++) {
            if (ecs_vec_get_t(&p->views, box_render_view_t, i)->debug.cascades) {
                result = true;
            }
        }
    }

    if (handle == BOX_RENDER_SHADER_TEXTURE_GRAPH) {
        for (i = 0; i < ecs_vec_count(&p->resources); i ++) {
            const box_render_resource_t *r = ecs_vec_get_t(
                &p->resources, box_render_resource_t, i);
            if (r->kind == BOX_RENDER_TEXTURE_GRAPH && r->op != BOX_RENDER_DESTROY) {
                result = true;
            }
        }
    }

    if (handle == BOX_RENDER_SHADER_BAKE && (ecs_vec_count(&p->bakes) ||
        ecs_vec_count(&p->reflections) || box_render_environment_processes(p)))
    {
        result = true;
    }

    return result || box_shader_batches_use(p, handle, use);
}

/** Rewrite the line of a GPU message from the preprocessed code to the source file and line.
 *
 * @param s The shader
 * @param message The message as label:line: text, consumed
 * @return The message as file:line: text, or the message when the line is unknown
 */
static char* box_shader_map_message(
    box_shader_t *s,
    char *message)
{
    char *result = message;
    size_t len = s->label ? strlen(s->label) : 0;
    if (!len || strncmp(message, s->label, len) || message[len] != ':') {
        goto done;
    }

    char *end;
    long line = strtol(message + len + 1, &end, 10);
    if (end == message + len + 1 || *end != ':' || line < 1 ||
        line > ecs_vec_count(&s->lines))
    {
        goto done;
    }

    box_shader_loc_t *loc = ecs_vec_get_t(&s->lines, box_shader_loc_t, (int32_t)line - 1);
    result = flecs_asprintf("%s:%d%s", *ecs_vec_get_t(&s->sources, char*, loc->file),
        loc->line, end);
    ecs_os_free(message);
done:
    return result;
}

/** Apply the compile results the GPU backend produced to the shaders and their status.
 *
 * @param world The world or a stage
 * @param state The module state
 */
static void box_shader_results(
    ecs_world_t *world,
    box_shader_state_t *state)
{
    box_render_shader_result_t r;
    while (box_render_gpu_shader_result(world, &r)) {
        ecs_map_iter_t it = ecs_map_iter(&state->shaders);
        while (ecs_map_next(&it)) {
            box_shader_t *s = ecs_map_ptr(&it);
            if (s->handle != r.handle || s->revision != r.revision) {
                continue;
            }

            if (s->awaited && r.revision >= s->awaited) {
                s->awaited = 0;
                state->arrived ++;
                state->waiting --;
            }

            ecs_os_free(s->gpu_error);
            s->gpu_error = r.message ? box_shader_map_message(s, r.message) : NULL;
            r.message = NULL;
            if (!s->prep_failed && ecs_has(world, s->entity, ShaderStatus)) {
                ecs_set(world, s->entity, ShaderStatus, {
                    .revision = s->revision,
                    .ok = s->gpu_error == NULL,
                    .error = s->gpu_error
                });
            }

            break;
        }

        ecs_os_free(r.message);
    }
}

/** Await the outcome of a shader the GPU backend received, unless the backend drops it: the
 * shadow clip shader of a device without clip distances.
 *
 * @param state The module state
 * @param s The shader
 * @param stats Counters of the GPU backend
 */
static void box_shader_await(
    box_shader_state_t *state,
    box_shader_t *s,
    const box_render_gpu_stats_t *stats)
{
    if (s->handle != BOX_RENDER_SHADER_SHADOW_CLIP || stats->clip_distances) {
        state->waiting += !s->awaited;
        s->awaited = s->revision;
        state->sent ++;
    }
}

/** Report the shader modules whose outcome did not arrive and the pipelines being created as
 * BOX_TASK_SHADERS, blocking. The task ends once every module arrived and no pipeline is
 * being created; its units are the modules and the pipelines since it started.
 *
 * @param world The world or a stage
 * @param state The module state
 * @param stats Counters of the GPU backend
 */
static void box_shader_report(
    ecs_world_t *world,
    box_shader_state_t *state,
    const box_render_gpu_stats_t *stats)
{
    int32_t waiting;
    if (stats->failed && state->waiting) {
        ecs_map_iter_t it = ecs_map_iter(&state->shaders);
        while (ecs_map_next(&it)) {
            ((box_shader_t*)ecs_map_ptr(&it))->awaited = 0;
        }

        state->waiting = 0;
    }

    waiting = state->waiting;
    bool busy = waiting || stats->pipelines_building > 0;
    if (busy && !state->task) {
        state->task = true;
        state->sent_base = state->sent - waiting;
        state->arrived_base = state->arrived;
        state->pipelines_base = stats->pipelines;
    }

    if (busy) {
        int32_t built = stats->pipelines - state->pipelines_base;
        int32_t modules = state->sent - state->sent_base;
        int32_t arrived = state->arrived - state->arrived_base;
        box_task_report(world, BOX_TASK_SHADERS, true, arrived + built,
            modules + built + stats->pipelines_building);
    } else if (state->task) {
        box_task_report(world, BOX_TASK_SHADERS, true, 0, BOX_TASK_END);
        state->task = false;
    }
}

/** Preprocess changed shaders and send new code and removed shaders to the renderer.
 *
 * Only the shaders in the list are looked at. One leaves it once it has nothing to preprocess
 * or send; an engine shader sent on demand stays until a packet uses it.
 *
 * @param it The iterator of the system
 */
static void BoxShaderExtract(
    ecs_iter_t *it)
{
    box_shader_state_t *state = it->ctx;
    ecs_world_t *world = it->stage;
    box_render_gpu_stats_t stats;
    box_shader_batches_t use = {0};
    bool gpu = box_render_gpu_stats(world, &stats);
    int32_t i, count, kept = 0;
    box_shader_backend(state, box_render_packet(world)->generation);
    box_shader_results(world, state);
    for (i = 0; i < ecs_vec_count(&state->destroyed); i ++) {
        box_render_packet_resource(box_render_packet(world), BOX_RENDER_SHADER,
            BOX_RENDER_DESTROY, *ecs_vec_get_t(&state->destroyed, uint32_t, i), 0);
    }

    ecs_vec_clear(&state->destroyed);
    count = ecs_vec_count(&state->active);
    for (i = 0; i < count; i ++) {
        box_shader_t *s = *ecs_vec_get_t(&state->active, box_shader_t*, i);
        if (s->builtin && !gpu) {
            s->listed = false;
            continue;
        }

        if (s->on_demand && !s->sent && !box_shader_used(box_render_packet(world), s->handle,
            &use))
        {
            *ecs_vec_get_t(&state->active, box_shader_t*, kept ++) = s;
            continue;
        }

        if (s->dirty) {
            box_shader_compile(world, state, s);
        }

        if (s->code && (!s->sent || s->pending)) {
            box_shader_send(world, s);
            if (gpu && !stats.failed) {
                box_shader_await(state, s, &stats);
            }
        }

        s->listed = false;
    }

    ecs_vec_set_count_t(NULL, &state->active, box_shader_t*, kept);
    if (gpu) {
        box_shader_report(world, state, &stats);
    }
}

/** Mark set shaders for preprocessing.
 *
 * @param it The iterator of the observer
 */
static void BoxShaderOnSet(
    ecs_iter_t *it)
{
    box_shader_state_t *state = it->ctx;
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        box_shader_t *s = box_shader_ensure(state, it->entities[i], 0);
        s->dirty = true;
        box_shader_list(state, s);
    }
}

/** Forget removed shaders and release them in the backend with the next packet.
 *
 * @param it The iterator of the observer
 */
static void BoxShaderOnRemove(
    ecs_iter_t *it)
{
    box_shader_state_t *state = it->ctx;
    bool alive = it->other_table && ecs_table_get_type(it->other_table)->count;
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        box_shader_t *s = ecs_map_get_deref(&state->shaders, box_shader_t, it->entities[i]);
        if (s && s->sent) {
            *ecs_vec_append_t(NULL, &state->destroyed, uint32_t) = s->handle;
        }

        if (s && s->awaited) {
            state->waiting --;
        }

        if (s && s->listed) {
            int32_t j, kept = 0, count = ecs_vec_count(&state->active);
            box_shader_t **active = ecs_vec_first(&state->active);
            for (j = 0; j < count; j ++) {
                if (active[j] != s) {
                    active[kept ++] = active[j];
                }
            }

            ecs_vec_set_count_t(NULL, &state->active, box_shader_t*, kept);
        }

        if (s) {
            ecs_map_remove(&state->shaders, it->entities[i]);
            box_shader_free(s);
        }

        box_file_watch_clear(it->world, state->watch, it->entities[i]);

        if (alive) {
            ecs_remove(it->stage, it->entities[i], ShaderStatus);
        }
    }
}

/** Create an engine shader with a fixed handle and defines.
 *
 * @param world The world
 * @param state The module state
 * @param parent Scope of the engine shaders
 * @param name Name of the shader entity
 * @param path WGSL file
 * @param defines Macros of the shader, NULL for none
 * @param handle Handle the backend knows the shader by
 * @param on_demand Send the shader once a batch draws with it instead of right away
 */
static void box_shader_builtin_defines(
    ecs_world_t *world,
    box_shader_state_t *state,
    ecs_entity_t parent,
    const char *name,
    const char *path,
    const char *defines,
    uint32_t handle,
    bool on_demand)
{
    ecs_entity_t e = ecs_entity(world, { .name = name, .parent = parent });
    box_shader_t *s = box_shader_ensure(state, e, handle);
    s->builtin = true;
    s->on_demand = on_demand;
    ecs_set(world, e, Shader, {
        .path = ECS_CONST_CAST(char*, path),
        .defines = ECS_CONST_CAST(char*, defines)
    });
}

/** Create an engine shader with a fixed handle.
 *
 * @param world The world
 * @param state The module state
 * @param parent Scope of the engine shaders
 * @param name Name of the shader entity
 * @param path WGSL file
 * @param handle Handle the backend knows the shader by
 * @param on_demand Send the shader once a batch draws with it instead of right away
 */
static void box_shader_builtin(
    ecs_world_t *world,
    box_shader_state_t *state,
    ecs_entity_t parent,
    const char *name,
    const char *path,
    uint32_t handle,
    bool on_demand)
{
    box_shader_builtin_defines(world, state, parent, name, path, NULL, handle, on_demand);
}

/** Write the record of a preprocessed shader: its name, its code and the file and line of every
 * line of the code, each ended by a null character.
 *
 * @param f The file
 * @param name Name of the shader
 * @param out The preprocessing of the shader
 */
static void box_shader_record(
    FILE *f,
    const char *name,
    const box_shader_output_t *out)
{
    int32_t i;
    const box_shader_loc_t *lines = ecs_vec_first(&out->lines);
    char **sources = ecs_vec_first(&out->sources);
    fprintf(f, "%s%c%s%c", name, '\0', out->code, '\0');
    for (i = 0; i < ecs_vec_count(&out->lines); i ++) {
        fprintf(f, "%s:%d\n", sources[lines[i].file], lines[i].line);
    }

    fputc('\0', f);
}

int box_shader_write(
    ecs_world_t *world,
    const char *path)
{
    int result = -1;
    bool failed = false;
    FILE *f = fopen(path, "wb");
    if (!f) {
        ecs_err("cannot open '%s' to write the shaders to", path);
        goto done;
    }

    ecs_iter_t it = ecs_each(world, Shader);
    while (ecs_each_next(&it)) {
        const Shader *shaders = ecs_field(&it, Shader, 0);
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            box_shader_output_t out;
            box_shader_preprocess(&(box_shader_desc_t){
                .path = shaders[i].path,
                .defines = shaders[i].defines
            }, &out);
            if (out.error) {
                ecs_err("%s", out.error);
                failed = true;
            } else {
                char *name = ecs_get_path(world, it.entities[i]);
                box_shader_record(f, name, &out);
                ecs_os_free(name);
            }

            box_shader_output_fini(&out);
        }
    }

    if (ferror(f)) {
        ecs_err("cannot write the shaders to '%s'", path);
        failed = true;
    }

    result = failed ? -1 : 0;
done:
    if (f && fclose(f)) {
        ecs_err("cannot write the shaders to '%s'", path);
        result = -1;
    }

    return result;
}

void BoxShaderImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxShader);
    ECS_IMPORT(world, BoxRender);
    ECS_IMPORT(world, BoxTask);

    ECS_META_COMPONENT(world, Shader);
    ecs_set_name_prefix(world, "Shader");
    ECS_META_COMPONENT(world, ShaderStatus);
    ecs_set_name_prefix(world, NULL);

    ecs_set_hooks(world, Shader, {
        .ctor = flecs_default_ctor,
        .dtor = box_shader_dtor,
        .copy = box_shader_copy,
        .move = box_shader_move
    });

    ecs_set_hooks(world, ShaderStatus, {
        .ctor = flecs_default_ctor,
        .dtor = box_shader_status_dtor,
        .copy = box_shader_status_copy,
        .move = box_shader_status_move
    });

    box_shader_state_t *state = ecs_os_calloc_t(box_shader_state_t);
    ecs_map_init(&state->shaders, NULL);
    ecs_vec_init_t(NULL, &state->destroyed, uint32_t, 0);
    ecs_vec_init_t(NULL, &state->active, box_shader_t*, 0);
    state->last_handle = BOX_RENDER_SHADER_FIRST - 1;
    state->watch = box_file_watch_kind(world, "shader", box_shader_changed, state);

    ECS_COMPONENT_DEFINE(world, RenderShaders);
    box_state_hooks(world, RenderShaders, box_shader_state_free);
    ecs_singleton_set(world, RenderShaders, { state });

    box_state_observer(world, RenderShaders, {
        .entity = ecs_entity(world, { .name = "OnSet" }),
        .query.terms = {{ .id = ecs_id(Shader) }},
        .events = { EcsOnSet },
        .callback = BoxShaderOnSet
    });

    box_state_observer(world, RenderShaders, {
        .entity = ecs_entity(world, { .name = "OnRemove" }),
        .query.terms = {{ .id = ecs_id(Shader) }},
        .events = { EcsOnRemove },
        .callback = BoxShaderOnRemove
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Extract" }),
        .phase = RenderExtract,
        .run = BoxShaderExtract,
        .ctx = state
    });

    ecs_entity_t builtin = ecs_entity(world, { .name = "builtin" });
    box_shader_builtin(world, state, builtin, "blit", "etc/shaders/blit.wgsl",
        BOX_RENDER_SHADER_BLIT, false);
    box_shader_builtin(world, state, builtin, "mesh", "etc/shaders/mesh.wgsl",
        BOX_RENDER_SHADER_MESH, true);
    box_shader_builtin(world, state, builtin, "mesh_extended", "etc/shaders/mesh_extended.wgsl",
        BOX_RENDER_SHADER_MESH_EXTENDED, true);
    box_shader_builtin_defines(world, state, builtin, "mesh_layers", "etc/shaders/mesh.wgsl",
        "BOX_TEXTURE_LAYERS", BOX_RENDER_SHADER_MESH_LAYERS, true);
    box_shader_builtin_defines(world, state, builtin, "mesh_extended_layers",
        "etc/shaders/mesh_extended.wgsl", "BOX_TEXTURE_LAYERS",
        BOX_RENDER_SHADER_MESH_EXTENDED_LAYERS, true);
    box_shader_builtin(world, state, builtin, "terrain", "etc/shaders/terrain.wgsl",
        BOX_RENDER_SHADER_TERRAIN, true);
    box_shader_builtin_defines(world, state, builtin, "terrain_layers",
        "etc/shaders/terrain.wgsl", "BOX_TEXTURE_LAYERS", BOX_RENDER_SHADER_TERRAIN_LAYERS, true);
    box_shader_builtin(world, state, builtin, "scatter", "etc/shaders/scatter.wgsl",
        BOX_RENDER_SHADER_SCATTER, true);
    box_shader_builtin(world, state, builtin, "compose", "etc/shaders/compose.wgsl",
        BOX_RENDER_SHADER_COMPOSE, true);
    box_shader_builtin(world, state, builtin, "cluster", "etc/shaders/cluster.wgsl",
        BOX_RENDER_SHADER_CLUSTER, true);
    box_shader_builtin(world, state, builtin, "shadow", "etc/shaders/shadow.wgsl",
        BOX_RENDER_SHADER_SHADOW, true);
    box_shader_builtin_defines(world, state, builtin, "shadow_clip", "etc/shaders/shadow.wgsl",
        "BOX_SHADOW_CLIP_DISTANCES", BOX_RENDER_SHADER_SHADOW_CLIP, true);
    box_shader_builtin(world, state, builtin, "cull", "etc/shaders/cull.wgsl",
        BOX_RENDER_SHADER_CULL, true);
    box_shader_builtin(world, state, builtin, "shape2d", "etc/shaders/shape2d.wgsl",
        BOX_RENDER_SHADER_SHAPE2D, true);
    box_shader_builtin(world, state, builtin, "tonemap", "etc/shaders/tonemap.wgsl",
        BOX_RENDER_SHADER_TONEMAP, true);
    box_shader_builtin(world, state, builtin, "exposure", "etc/shaders/exposure.wgsl",
        BOX_RENDER_SHADER_EXPOSURE, true);
    box_shader_builtin(world, state, builtin, "bloom", "etc/shaders/bloom.wgsl",
        BOX_RENDER_SHADER_BLOOM, true);
    box_shader_builtin(world, state, builtin, "smaa", "etc/shaders/smaa.wgsl",
        BOX_RENDER_SHADER_SMAA, true);
    box_shader_builtin(world, state, builtin, "fxaa", "etc/shaders/fxaa.wgsl",
        BOX_RENDER_SHADER_FXAA, true);
    box_shader_builtin(world, state, builtin, "grading", "etc/shaders/grading.wgsl",
        BOX_RENDER_SHADER_GRADING, true);
    box_shader_builtin(world, state, builtin, "vignette", "etc/shaders/vignette.wgsl",
        BOX_RENDER_SHADER_VIGNETTE, true);
    box_shader_builtin(world, state, builtin, "chromatic_aberration",
        "etc/shaders/chromatic_aberration.wgsl", BOX_RENDER_SHADER_CHROMATIC_ABERRATION, true);
    box_shader_builtin(world, state, builtin, "depth_of_field",
        "etc/shaders/depth_of_field.wgsl", BOX_RENDER_SHADER_DEPTH_OF_FIELD, true);
    box_shader_builtin(world, state, builtin, "gtao", "etc/shaders/gtao.wgsl",
        BOX_RENDER_SHADER_GTAO, true);
    box_shader_builtin(world, state, builtin, "fog", "etc/shaders/fog.wgsl",
        BOX_RENDER_SHADER_FOG, true);
    box_shader_builtin(world, state, builtin, "bake_sh", "etc/shaders/bake_sh.wgsl",
        BOX_RENDER_SHADER_BAKE, true);
    box_shader_builtin(world, state, builtin, "atmosphere", "etc/shaders/atmosphere.wgsl",
        BOX_RENDER_SHADER_ATMOSPHERE, true);
    box_shader_builtin(world, state, builtin, "environment", "etc/shaders/environment.wgsl",
        BOX_RENDER_SHADER_ENVIRONMENT, true);
    box_shader_builtin(world, state, builtin, "particle_sim", "etc/shaders/particle_sim.wgsl",
        BOX_RENDER_SHADER_PARTICLE_SIM, true);
    box_shader_builtin(world, state, builtin, "particle_draw",
        "etc/shaders/particle_draw.wgsl", BOX_RENDER_SHADER_PARTICLE_DRAW, true);
    box_shader_builtin(world, state, builtin, "particle_cull",
        "etc/shaders/particle_cull.wgsl", BOX_RENDER_SHADER_PARTICLE_CULL, true);
    box_shader_builtin(world, state, builtin, "grass_place", "etc/shaders/grass_place.wgsl",
        BOX_RENDER_SHADER_GRASS_PLACE, true);
    box_shader_builtin(world, state, builtin, "grass", "etc/shaders/grass.wgsl",
        BOX_RENDER_SHADER_GRASS, true);
    box_shader_builtin(world, state, builtin, "transmission", "etc/shaders/transmission.wgsl",
        BOX_RENDER_SHADER_TRANSMISSION, true);
    box_shader_builtin(world, state, builtin, "planar", "etc/shaders/planar.wgsl",
        BOX_RENDER_SHADER_PLANAR, true);
    box_shader_builtin(world, state, builtin, "water_ripples",
        "etc/shaders/water_ripples.wgsl", BOX_RENDER_SHADER_WATER_RIPPLES, true);
    box_shader_builtin(world, state, builtin, "water_spectrum",
        "etc/shaders/water_spectrum.wgsl", BOX_RENDER_SHADER_WATER_SPECTRUM, true);
    box_shader_builtin(world, state, builtin, "impostor", "etc/shaders/impostor.wgsl",
        BOX_RENDER_SHADER_IMPOSTOR, true);
    box_shader_builtin(world, state, builtin, "fog_volume", "etc/shaders/fog_volume.wgsl",
        BOX_RENDER_SHADER_FOG_VOLUME, true);
    box_shader_builtin(world, state, builtin, "planet_atmosphere",
        "etc/shaders/planet_atmosphere.wgsl", BOX_RENDER_SHADER_PLANET_ATMOSPHERE, true);
    box_shader_builtin(world, state, builtin, "star_field", "etc/shaders/star_field.wgsl",
        BOX_RENDER_SHADER_STAR_FIELD, true);
    box_shader_builtin(world, state, builtin, "debug_grid", "etc/shaders/debug_grid.wgsl",
        BOX_RENDER_SHADER_DEBUG_GRID, true);
    box_shader_builtin(world, state, builtin, "debug_wire", "etc/shaders/debug_wire.wgsl",
        BOX_RENDER_SHADER_DEBUG_WIRE, true);
    box_shader_builtin(world, state, builtin, "debug_probes", "etc/shaders/debug_probes.wgsl",
        BOX_RENDER_SHADER_DEBUG_PROBES, true);
    box_shader_builtin(world, state, builtin, "debug_overdraw",
        "etc/shaders/debug_overdraw.wgsl", BOX_RENDER_SHADER_DEBUG_OVERDRAW, true);
    box_shader_builtin(world, state, builtin, "debug_bvh", "etc/shaders/debug_bvh.wgsl",
        BOX_RENDER_SHADER_DEBUG_BVH, true);
    box_shader_builtin(world, state, builtin, "debug_frustum",
        "etc/shaders/debug_frustum.wgsl", BOX_RENDER_SHADER_DEBUG_FRUSTUM, true);
    box_shader_builtin(world, state, builtin, "debug_cascades",
        "etc/shaders/debug_cascades.wgsl", BOX_RENDER_SHADER_DEBUG_CASCADES, true);
    box_shader_builtin(world, state, builtin, "texture_graph", "etc/shaders/texture_graph.wgsl",
        BOX_RENDER_SHADER_TEXTURE_GRAPH, true);
}
