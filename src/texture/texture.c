/**
 * @file texture/texture.c
 * @brief Texture components and the loads of TexturePath and TextureGen on the job system.
 *
 * Setting a TexturePath submits a decode job, a TextureGen a generation job (gen.c); its completion
 * writes Texture and TextureStatus and queues the pixels in the registry, which the render
 * extract sends. The file watch loads the image again when the file the decode read changes.
 */

#define BOX_TEXTURE_IMPL
#include "texture.h"
#include "../render/render.h"
#include "../render/textures.h"
#include <math.h>
#include <stdarg.h>
#include <stdlib.h>

ECS_COMPONENT_DECLARE(TextureStatus);
ECS_COMPONENT_DECLARE(TextureRegistry);
ECS_COMPONENT_DECLARE(TexturePixels);
ECS_COMPONENT_DECLARE(TextureEntry);
ECS_COMPONENT_DECLARE(TexPalette);
ECS_COMPONENT_DECLARE(TexRescale);
ECS_COMPONENT_DECLARE(TexTiledNoise);
ECS_COMPONENT_DECLARE(TexTiledCells);

/** Loading textures a timed out headless wait names in its warning */
#define BOX_TEXTURE_WARN_NAMES (4)

/** Free a registry and the images it still holds.
 *
 * @param ptr The registry
 */
static void box_textures_free(
    void *ptr)
{
    box_textures_t *t = ptr;
    ecs_map_iter_t it = ecs_map_iter(&t->gen_dirty);
    while (ecs_map_next(&it)) {
        ecs_os_free(ecs_map_ptr(&it));
    }

    ecs_map_fini(&t->gen_dirty);
    box_texture_graphs_fini(t);
    box_texture_caches_fini(t);
    ecs_vec_fini_t(NULL, &t->queued, ecs_entity_t);
    ecs_vec_fini_t(NULL, &t->released, uint32_t);
    ecs_vec_fini_t(NULL, &t->free_handles, uint32_t);
    ecs_vec_fini_t(NULL, &t->readback_dirty, ecs_entity_t);
    ecs_map_fini(&t->handles);
    ecs_os_free(t);
}

box_textures_t* box_textures_get(
    const ecs_world_t *world)
{
    const TextureRegistry *r = ecs_id(TextureRegistry)
        ? ecs_singleton_get(world, TextureRegistry)
        : NULL;

    return r ? r->textures : NULL;
}

uint32_t box_textures_handle(
    const box_textures_t *t,
    ecs_entity_t e)
{
    uint32_t result = 0;
    const box_texture_t *tex;
    if (!t || !e) {
        goto done;
    }

    tex = box_texture_entry(t, e);
    if (tex && tex->sent) {
        result = tex->handle;
    }

done:
    return result;
}

uint32_t box_textures_revision(
    const box_textures_t *t,
    ecs_entity_t e)
{
    const box_texture_t *tex = box_texture_entry(t, e);

    return tex ? tex->revision : 0;
}

/** Compute the texture quality and the sampler anisotropy from the surfaces: the most any
 * surface asks for, the defaults without surfaces.
 *
 * @param world The world or a stage
 * @param t The registry, receives the quality and the anisotropy
 * @param force Compute them also when no surface changed since the last time
 * @return Whether a quality that was computed before changed
 */
static bool box_textures_surfaces_read(
    const ecs_world_t *world,
    box_textures_t *t,
    bool force)
{
    int32_t quality = 0, anisotropy = 0, previous = t->quality, i;
    bool result = false;
    if (!force && !ecs_query_changed(t->surfaces)) {
        goto done;
    }

    ecs_iter_t it = ecs_query_iter(world, t->surfaces);
    while (ecs_query_next(&it)) {
        const Surface *s = ecs_field(&it, Surface, 0);
        for (i = 0; i < it.count; i ++) {
            int32_t q = s[i].texture_quality ? (int32_t)s[i].texture_quality
                : BOX_TEXTURE_QUALITY_DEFAULT;
            int32_t a = s[i].anisotropy == AnisotropyDefault
                ? BOX_RENDER_ANISOTROPY_DEFAULT
                : (int32_t)s[i].anisotropy;
            quality = q > quality ? q : quality;
            anisotropy = a > anisotropy ? a : anisotropy;
        }
    }

    anisotropy = anisotropy ? anisotropy : BOX_RENDER_ANISOTROPY_DEFAULT;
    t->quality = quality ? quality : BOX_TEXTURE_QUALITY_DEFAULT;
    t->anisotropy = (uint32_t)(anisotropy > 16 ? 16 : anisotropy);
    result = previous && previous != t->quality;
done:
    return result;
}

uint32_t box_textures_anisotropy(
    const ecs_world_t *world,
    box_textures_t *t)
{
    if (!t->anisotropy) {
        box_textures_surfaces_read(world, t, true);
    }

    return t->anisotropy;
}

/** Write the status of a texture. A change of its state or revision builds the graphs that
 * sample it again.
 *
 * @param world The world or a stage
 * @param e The texture entity
 * @param state Progress of the load
 * @param revision Loads that succeeded
 * @param error Why the load failed, NULL unless it failed
 */
void box_texture_status(
    ecs_world_t *world,
    ecs_entity_t e,
    LoadState state,
    int32_t revision,
    const char *error)
{
    const TextureStatus *prev = ecs_get(world, e, TextureStatus);
    box_textures_t *t = box_textures_get(world);
    if (t && (!prev || prev->state != state || prev->revision != revision)) {
        box_texture_graphs_touch(t, e);
    }

    ecs_set(world, e, TextureStatus, {
        .state = state,
        .revision = revision,
        .error = ECS_CONST_CAST(char*, error)
    });
}

/** Get the loads of a texture that succeeded.
 *
 * @param world The world or a stage
 * @param e The texture entity
 * @return The revision of its status, 0 without one
 */
int32_t box_texture_revision(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const TextureStatus *status = ecs_get(world, e, TextureStatus);

    return status ? status->revision : 0;
}

/** Decode or generate the image of a job on a worker thread.
 *
 * @param ctx The job
 */
static void box_texture_work(
    void *ctx)
{
    box_texture_job_t *job = ctx;
    if (job->graph) {
        box_texture_generate(job);
    } else {
        box_texture_decode(job);
    }
}

void box_texture_accept(
    ecs_world_t *world,
    box_textures_t *t,
    box_texture_t *tex,
    uint8_t *pixels,
    int32_t width,
    int32_t height,
    bool single_channel)
{
    ecs_entity_t e = tex->entity;
    int32_t revision = box_texture_revision(world, e);
    ecs_os_free(tex->pixels);
    tex->pixels = pixels;
    tex->width = width;
    tex->height = height;
    tex->single_channel = single_channel;
    if (!tex->queued) {
        tex->queued = true;
        *ecs_vec_append_t(NULL, &t->queued, ecs_entity_t) = e;
    }

    ecs_set(world, e, Texture, { .width = width, .height = height });
    box_texture_status(world, e, LoadReady, revision + 1, NULL);
}

/** Hand the images of a generation to the textures whose newest load it is.
 *
 * @param world The world
 * @param t The registry
 * @param job The job of the generation
 */
static void box_texture_gen_complete(
    ecs_world_t *world,
    box_textures_t *t,
    box_texture_job_t *job)
{
    int32_t i;
    if (job->error) {
        ecs_err("%s", job->error);
    }

    box_texture_cache_gen_store(world, t, job);
    for (i = 0; i < job->output_count; i ++) {
        ecs_entity_t e = job->entities[i];
        box_texture_t *tex = box_texture_entry(t, e);
        if (!tex || tex->request != job->requests[i]) {
            continue;
        }

        if (job->error) {
            box_texture_status(world, e, LoadFailed, box_texture_revision(world, e),
                job->error);
            continue;
        }

        box_texture_accept(world, t, tex, job->outputs[i].pixels, job->graph->width,
            job->graph->height, job->outputs[i].format == GraphSingle);
        job->outputs[i].pixels = NULL;
    }
}

/** Hand the result of the newest load of a texture to it, or the images of a generation to
 * the textures whose newest load it is.
 *
 * @param world The world
 * @param ctx The job
 */
static void box_texture_complete(
    ecs_world_t *world,
    void *ctx)
{
    box_texture_job_t *job = ctx;
    box_textures_t *t = box_textures_get(world);
    box_texture_t *tex = box_texture_entry(t, job->entity);
    if (job->error) {
        box_job_fail(world, job->error);
    }

    if (job->graph) {
        box_texture_gen_complete(world, t, job);
        goto done;
    }

    if (!tex) {
        goto done;
    }

    int32_t revision = box_texture_revision(world, job->entity);
    if (job->error) {
        ecs_err("%s", job->error);
        box_texture_status(world, job->entity, LoadFailed, revision, job->error);
        goto done;
    }

    box_texture_accept(world, t, tex, job->pixels, job->width, job->height,
        job->single_channel);
    job->pixels = NULL;
done:
    return;
}

/** Free a job after its completion, or at shutdown instead of it.
 *
 * @param ctx The job
 */
static void box_texture_job_free(
    void *ctx)
{
    box_texture_job_t *job = ctx;
    ecs_os_free(job->path);
    int32_t i;
    box_texture_graph_free(job->graph);
    ecs_os_free(job->steps);
    for (i = 0; i < job->output_count; i ++) {
        ecs_os_free(job->outputs[i].pixels);
    }

    for (i = 0; job->cache && i < job->output_count; i ++) {
        ecs_os_free(job->cache[i]);
    }

    ecs_os_free(job->cache);
    ecs_os_free(job->outputs);
    ecs_os_free(job->entities);
    ecs_os_free(job->requests);
    ecs_os_free(job->file.path);
    ecs_os_free(job->pixels);
    ecs_os_free(job->error);
    ecs_os_free(job);
}

box_texture_t* box_texture_entry(
    const box_textures_t *t,
    ecs_entity_t e)
{
    const TextureEntry *entry = t && e && ecs_is_alive(t->world, e)
        ? ecs_get(t->world, e, TextureEntry)
        : NULL;

    return entry ? entry->texture : NULL;
}

/** Free a registry entry and the image, graph and reached entities it owns.
 *
 * @param tex The entry, may be NULL
 */
static void box_texture_entry_free(
    box_texture_t *tex)
{
    if (tex) {
        ecs_os_free(tex->pixels);
        box_texture_graph_free(tex->graph);
        box_texture_cache_free(tex->cache);
        ecs_vec_fini_t(NULL, &tex->reached, ecs_entity_t);
        ecs_os_free(tex);
    }
}

/** Create the registry entries of TextureEntry components.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_texture_entry_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TextureEntry *entries = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        entries[i].texture = ecs_os_calloc_t(box_texture_t);
        ecs_vec_init_t(NULL, &entries[i].texture->reached, ecs_entity_t, 0);
    }
}

/** Free the registry entries of TextureEntry components.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_texture_entry_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TextureEntry *entries = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_texture_entry_free(entries[i].texture);
    }
}

/** Move TextureEntry components into constructed ones, freeing the entries they had.
 *
 * @param dst The destination components
 * @param src The source components, left without an entry
 * @param count Number of components
 * @param ti Type info
 */
static void box_texture_entry_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TextureEntry *d = dst, *s = src;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_texture_entry_free(d[i].texture);
        d[i].texture = s[i].texture;
        s[i].texture = NULL;
    }
}

/** Move TextureEntry components into unconstructed ones.
 *
 * @param dst The destination components
 * @param src The source components, left without an entry
 * @param count Number of components
 * @param ti Type info
 */
static void box_texture_entry_move_ctor(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TextureEntry *d = dst, *s = src;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        d[i].texture = s[i].texture;
        s[i].texture = NULL;
    }
}

/** Keep the entries of copied TextureEntry components: an entry belongs to one entity.
 *
 * @param dst The destination components
 * @param src The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_texture_entry_copy(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)dst;
    (void)src;
    (void)count;
    (void)ti;
}

/** Give the entries of added TextureEntry components their entity.
 *
 * @param it The iterator of the hook
 */
static void box_texture_entry_on_add(
    ecs_iter_t *it)
{
    TextureEntry *entries = ecs_field(it, TextureEntry, 0);
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        entries[i].texture->entity = it->entities[i];
    }
}

/** Release the backend image and graph of removed registry entries, outside of world fini.
 *
 * @param it The iterator of the hook
 */
static void box_texture_entry_on_remove(
    ecs_iter_t *it)
{
    box_textures_t *t = ecs_is_fini(it->world) ? NULL : box_textures_get(it->world);
    TextureEntry *entries = ecs_field(it, TextureEntry, 0);
    int32_t i;
    for (i = 0; t && i < it->count; i ++) {
        box_texture_t *tex = entries[i].texture;
        if (tex->handle && tex->graph_sent) {
            *ecs_vec_append_t(NULL, &t->graph_released, uint32_t) = tex->handle;
        }

        if (tex->handle) {
            *ecs_vec_append_t(NULL, &t->released, uint32_t) = tex->handle;
            ecs_map_remove(&t->handles, tex->handle);
            t->bind_serial ++;
        }

        box_texture_graphs_touch(t, it->entities[i]);
        box_texture_graph_clear(t, tex);
    }
}

/** Fail the load of a texture without a job, dropping the result of the load in flight.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param e The texture entity
 * @param error Why it failed
 */
void box_texture_cancel(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t e)
{
    box_texture_t *tex = box_texture_entry(t, e);
    box_job_cancel(world, t->loads, e);
    if (tex) {
        tex->request ++;
    }
}

void box_texture_fail(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t e,
    const char *error)
{
    box_texture_cancel(world, t, e);
    ecs_err("%s", error);
    box_texture_status(world, e, LoadFailed, box_texture_revision(world, e), error);
}

/** Fail the load of a texture without a job with an error that names the texture.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param e The texture entity
 * @param fmt Format of the problem, after the name of the texture
 * @param ... Arguments of the format
 */
static void box_texture_failf(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t e,
    const char *fmt,
    ...)
{
    va_list args;
    va_start(args, fmt);
    char *problem = flecs_vasprintf(fmt, args);
    va_end(args);
    char *name = ecs_get_path(world, e);
    char *error = flecs_asprintf("texture '%s': %s", name, problem);
    box_texture_fail(world, t, e, error);
    ecs_os_free(error);
    ecs_os_free(name);
    ecs_os_free(problem);
}

/** Submit the job of a texture: the decode of a file or a generation.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param e The texture entity
 * @param job The job with what to load, takes ownership
 */
static void box_texture_submit(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t e,
    box_texture_job_t *job)
{
    int32_t revision = box_texture_revision(world, e);
    box_texture_t *tex = box_texture_entry(t, e);
    job->entity = e;
    if (tex) {
        tex->request ++;
    }

    box_texture_status(world, e, LoadPending, revision, NULL);
    if (box_job_submit(world, &(box_job_desc_t){
        .work = box_texture_work,
        .complete = box_texture_complete,
        .ctx_free = box_texture_job_free,
        .ctx = job,
        .group = t->loads,
        .entity = e,
        .file = &job->file
    })) {
        box_texture_cancel(world, t, e);
        box_texture_status(world, e, LoadFailed, revision, "cannot submit the load job");
        box_texture_job_free(job);
    }
}

/** Get the largest dimension of the loads, computing it on first use.
 *
 * @param world The world or a stage
 * @param t The registry
 * @return The texture quality
 */
static int32_t box_texture_quality_of(
    const ecs_world_t *world,
    box_textures_t *t)
{
    if (!t->quality) {
        box_textures_surfaces_read(world, t, true);
    }

    return t->quality;
}

void box_texture_capped_size(
    const ecs_world_t *world,
    box_textures_t *t,
    int32_t width,
    int32_t height,
    int32_t *width_out,
    int32_t *height_out)
{
    double w = width > 0 ? width : 512;
    box_texture_cap(w, height > 0 ? height : w, box_texture_quality_of(world, t), width_out,
        height_out);
}

/** Submit a decode of the TexturePath of an entity.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param e The texture entity
 * @param path Its TexturePath
 */
static void box_texture_request(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t e,
    const TexturePath *path)
{
    box_texture_job_t *job = ecs_os_calloc_t(box_texture_job_t);
    job->path = path->path ? ecs_os_strdup(path->path) : NULL;
    job->request_width = path->width;
    job->request_height = path->height;
    job->quality = box_texture_quality_of(world, t);
    job->linear = path->linear;
    job->single_channel = path->single_channel;
    box_texture_submit(world, t, e, job);
}

/** Get the entity with the layers of the TextureGen of an entity: its source or itself. A
 * source that is deleted, has no TextureGen with layers, or a TextureGen that cannot be lowered
 * fails it.
 *
 * @param world The world
 * @param t The registry
 * @param e The texture entity
 * @param gen Its TextureGen
 * @return The entity with the layers, 0 when e failed
 */
static ecs_entity_t box_texture_gen_field(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t e,
    const TextureGen *gen)
{
    const TextureGen *field = gen;
    ecs_entity_t result = e;
    char *error = NULL;
    if (gen->source) {
        bool exists = ecs_is_alive(world, gen->source);
        field = exists ? ecs_get(world, gen->source, TextureGen) : NULL;
        result = gen->source;
        if (!field || !ecs_vec_count(&field->layers)) {
            char *source = exists ? ecs_get_path(world, gen->source) : NULL;
            const char *deleted = exists ? NULL : ecs_map_get_deref(&t->gen_dirty, char,
                gen->source);
            const char *source_name = source ? source : deleted;
            box_texture_failf(world, t, e, "source '%s' has no Gen with layers",
                source_name ? source_name : "(deleted)");
            ecs_os_free(source);
            result = 0;
            goto done;
        }
    }

    error = box_texture_gen_check(gen, field);
    if (error) {
        box_texture_failf(world, t, e, "%s", error);
        ecs_os_free(error);
        result = 0;
    }

done:
    return result;
}

/** Lower the TextureGens of the textures whose layers are those of one field to one graph and
 * submit its evaluation on the CPU, which makes the height field once for all of them.
 *
 * @param world The world
 * @param t The registry
 * @param field The entity with the layers
 * @param entities The texture entities, each with a TextureGen checked against field
 * @param count Number of texture entities
 */
static void box_texture_gen_submit(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t field,
    const ecs_entity_t *entities,
    int32_t count)
{
    const TextureGen **gens = ecs_os_malloc_n(const TextureGen*, count);
    int32_t *nodes = ecs_os_malloc_n(int32_t, count), i;
    box_texture_cpu_step_t *steps = NULL;
    char *error = NULL;
    for (i = 0; i < count; i ++) {
        gens[i] = ecs_get(world, entities[i], TextureGen);
    }

    box_texture_graph_t *graph = box_texture_gen_lower(world, t,
        ecs_get(world, field, TextureGen), gens, count, nodes, &error);
    if (graph) {
        error = box_texture_graph_cpu_steps(t, graph, &steps);
    }

    box_texture_job_t *job = ecs_os_calloc_t(box_texture_job_t);
    job->graph = graph;
    job->steps = steps;
    job->output_count = count;
    job->outputs = ecs_os_calloc_n(box_texture_cpu_output_t, count);
    job->entities = ecs_os_memdup_n(entities, ecs_entity_t, count);
    job->requests = ecs_os_malloc_n(uint32_t, count);
    for (i = 0; i < count; i ++) {
        box_texture_t *tex = box_texture_entry(t, entities[i]);
        job->outputs[i].node = nodes[i];
        job->outputs[i].format = gens[i]->output == GenAlbedo ? GraphColor
            : gens[i]->output == GenNormal ? GraphLinear : GraphSingle;
        job->requests[i] = tex ? ++ tex->request : 0;
    }

    ecs_os_free(gens);
    ecs_os_free(nodes);
    for (i = 0; i < count; i ++) {
        box_texture_status(world, entities[i], LoadPending,
            box_texture_revision(world, entities[i]), NULL);
    }

    if (error) {
        for (i = 0; i < count; i ++) {
            box_texture_failf(world, t, entities[i], "%s", error);
        }

        ecs_os_free(error);
        box_texture_job_free(job);
        goto done;
    }

    box_texture_cache_gen_files(world, t, field, job);
    if (box_job_submit(world, &(box_job_desc_t){
        .work = box_texture_work,
        .complete = box_texture_complete,
        .ctx_free = box_texture_job_free,
        .ctx = job,
        .group = t->gens,
        .target = field
    })) {
        for (i = 0; i < count; i ++) {
            box_texture_cancel(world, t, entities[i]);
            box_texture_status(world, entities[i], LoadFailed,
                box_texture_revision(world, entities[i]), "cannot submit the load job");
        }

        box_texture_job_free(job);
    }

done:
    return;
}

/** Order texture entities by the entity with their layers.
 *
 * @param a The first pair of the entity with the layers and the texture entity
 * @param b The second pair
 * @return Below 0, 0 or above 0 as a orders before, with or after b
 */
static int box_texture_gen_compare(
    const void *a,
    const void *b)
{
    const ecs_entity_t *x = a, *y = b;
    int result = (x[0] > y[0]) - (x[0] < y[0]);

    return result ? result : (x[1] > y[1]) - (x[1] < y[1]);
}

/** Mark a set TextureGen, so the next update generates it and the textures derived from it
 * once. It is loading from now on.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param e The texture entity
 */
static void box_texture_gen_mark(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t e)
{
    ecs_map_ensure(&t->gen_dirty, e);
    box_texture_cancel(world, t, e);
    box_texture_status(world, e, LoadPending, box_texture_revision(world, e), NULL);
}

/** Generate the TextureGens set since the last update and the textures derived from them or
 * from a removed TextureGen, once each, the textures of one field in one job.
 *
 * @param world The world
 * @param t The registry
 */
static void box_textures_gen_update(
    ecs_world_t *world,
    box_textures_t *t)
{
    ecs_vec_t marked, pairs;
    int32_t i, j, count;
    if (!ecs_map_count(&t->gen_dirty)) {
        goto done;
    }

    ecs_iter_t it = ecs_query_iter(world, t->gen_query);
    while (ecs_query_next(&it)) {
        const TextureGen *gen = ecs_field(&it, TextureGen, 0);
        for (i = 0; i < it.count; i ++) {
            if (gen[i].source && ecs_map_get(&t->gen_dirty, gen[i].source)) {
                ecs_map_ensure(&t->gen_dirty, it.entities[i]);
            }
        }
    }

    ecs_vec_init_t(NULL, &marked, ecs_entity_t, ecs_map_count(&t->gen_dirty));
    ecs_map_iter_t mit = ecs_map_iter(&t->gen_dirty);
    while (ecs_map_next(&mit)) {
        *ecs_vec_append_t(NULL, &marked, ecs_entity_t) = ecs_map_key(&mit);
    }

    count = ecs_vec_count(&marked);
    ecs_vec_init_t(NULL, &pairs, ecs_entity_t, count * 2);
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&marked, ecs_entity_t, i), field;
        const TextureGen *gen = ecs_is_alive(world, e) ? ecs_get(world, e, TextureGen) : NULL;
        if (!gen || ecs_has(world, e, TexturePath) || ecs_has(world, e, TextureGraph)) {
            continue;
        }

        field = box_texture_gen_field(world, t, e, gen);
        if (field) {
            *ecs_vec_append_t(NULL, &pairs, ecs_entity_t) = field;
            *ecs_vec_append_t(NULL, &pairs, ecs_entity_t) = e;
        }
    }

    count = ecs_vec_count(&pairs) / 2;
    ecs_entity_t *pair = ecs_vec_first_t(&pairs, ecs_entity_t);
    if (count) {
        qsort(pair, (size_t)count, 2 * sizeof(ecs_entity_t), box_texture_gen_compare);
    }

    for (i = 0; i < count; i = j) {
        ecs_vec_clear(&marked);
        for (j = i; j < count && pair[j * 2] == pair[i * 2]; j ++) {
            *ecs_vec_append_t(NULL, &marked, ecs_entity_t) = pair[j * 2 + 1];
        }

        box_texture_gen_submit(world, t, pair[i * 2], ecs_vec_first_t(&marked, ecs_entity_t),
            ecs_vec_count(&marked));
    }

    ecs_vec_fini_t(NULL, &pairs, ecs_entity_t);

    mit = ecs_map_iter(&t->gen_dirty);
    while (ecs_map_next(&mit)) {
        ecs_os_free(ecs_map_ptr(&mit));
    }

    ecs_map_clear(&t->gen_dirty);
    ecs_vec_fini_t(NULL, &marked, ecs_entity_t);
done:
    return;
}

/** Hand the image of a TexturePixels to its texture at once, dropping a load in flight.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param e The texture entity
 * @param pixels Its TexturePixels
 */
static void box_texture_set_pixels(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t e,
    const TexturePixels *pixels)
{
    box_texture_t *tex = box_texture_entry(t, e);
    int32_t size = pixels->width * pixels->height * (pixels->single_channel ? 1 : 4);
    box_texture_cancel(world, t, e);
    if (!tex) {
        goto done;
    }

    ecs_os_free(tex->pixels);
    tex->pixels = NULL;
    if (!pixels->pixels || pixels->width <= 0 || pixels->height <= 0) {
        box_texture_status(world, e, LoadPending, box_texture_revision(world, e), NULL);
        goto done;
    }

    box_texture_accept(world, t, tex, ecs_os_memdup(pixels->pixels, size), pixels->width,
        pixels->height, pixels->single_channel);
done:
    return;
}

void box_texture_load(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t e)
{
    const TexturePath *path = ecs_get(world, e, TexturePath);
    const TextureGen *gen = ecs_get(world, e, TextureGen);
    const TextureGraph *graph = ecs_get(world, e, TextureGraph);
    const TexturePixels *pixels = path || gen || graph
        ? NULL
        : ecs_get(world, e, TexturePixels);
    if (pixels) {
        box_texture_set_pixels(world, t, e, pixels);
    } else if (graph && (path || gen)) {
        box_texture_failf(world, t, e, "has both a Graph and a %s", path ? "Path" : "Gen");
    } else if (graph) {
        box_texture_graph_request(world, t, e);
    } else if (path && gen) {
        box_texture_failf(world, t, e, "has both a Path and a Gen");
    } else if (path) {
        box_texture_request(world, t, e, path);
    } else if (gen) {
        box_texture_gen_mark(world, t, e);
    }
}

void box_textures_reload(
    ecs_world_t *world,
    box_textures_t *t)
{
    ecs_vec_t entities;
    int32_t i;
    ecs_vec_init_t(NULL, &entities, ecs_entity_t, 0);
    ecs_iter_t it = ecs_query_iter(world, t->entries);
    while (ecs_query_next(&it)) {
        const TextureEntry *entries = ecs_field(&it, TextureEntry, 0);
        for (i = 0; i < it.count; i ++) {
            t->bind_serial += entries[i].texture->sent;
            entries[i].texture->sent = false;
            *ecs_vec_append_t(NULL, &entities, ecs_entity_t) = it.entities[i];
        }
    }

    for (i = 0; i < ecs_vec_count(&entities); i ++) {
        box_texture_load(world, t, *ecs_vec_get_t(&entities, ecs_entity_t, i));
    }

    ecs_vec_fini_t(NULL, &entities, ecs_entity_t);
}

/** Load the image of a texture again whose file changed, called by the file watch.
 *
 * @param world The world
 * @param ctx Unused
 * @param owner The texture entity
 */
static void box_texture_changed(
    ecs_world_t *world,
    void *ctx,
    ecs_entity_t owner)
{
    box_textures_t *t = box_textures_get(world);
    const TexturePath *path = t && ecs_is_alive(world, owner)
        ? ecs_get(world, owner, TexturePath)
        : NULL;
    (void)ctx;
    if (path) {
        box_texture_load(world, t, owner);
    } else if (t) {
        box_texture_node_kind_reload(world, t, owner);
    }
}

/** Load the image of every set TexturePath, which stops watching the file of the previous one.

 *
 * @param it The iterator of the observer
 */
static void BoxTextureOnSet(
    ecs_iter_t *it)
{
    box_textures_t *t = box_textures_get(it->world);
    int32_t i;
    if (!t) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        box_file_watch_clear(it->world, t->watch, it->entities[i]);
        box_texture_load(it->stage, t, it->entities[i]);
    }

done:
    return;
}

/** Load the texture of every set TextureGen: the next update generates it and the textures
 * derived from it.
 *
 * @param it The iterator of the observer
 */
static void BoxTextureGenOnSet(
    ecs_iter_t *it)
{
    box_textures_t *t = box_textures_get(it->world);
    int32_t i;
    if (!t) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        box_texture_load(it->stage, t, it->entities[i]);
    }

done:
    return;
}

/** Forget a texture entity that stays alive without a source: remove its registry entry,
 * which releases its backend image, its Texture and its TextureStatus.
 *
 * @param world The world or a stage
 * @param e The texture entity
 */
static void box_texture_forget(
    ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_remove(world, e, TextureEntry);
    ecs_remove(world, e, Texture);
    ecs_remove(world, e, TextureStatus);
}

/** Forget the textures that stay alive whose TexturePixels is removed, unless a TexturePath,
 * a TextureGen or a TextureGraph stays to load them.
 *
 * @param it The iterator of the observer
 */
static void BoxTexturePixelsOnRemove(
    ecs_iter_t *it)
{
    bool alive = it->other_table && ecs_table_get_type(it->other_table)->count;
    bool keep = alive && (ecs_table_has_id(it->world, it->other_table, ecs_id(TexturePath)) ||
        ecs_table_has_id(it->world, it->other_table, ecs_id(TextureGen)) ||
        ecs_table_has_id(it->world, it->other_table, ecs_id(TextureGraph)));
    int32_t i;
    if (!alive || keep || ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        box_texture_forget(it->stage, it->entities[i]);
    }

done:
    return;
}

/** Free the image of TexturePixels components.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_texture_pixels_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TexturePixels *p = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_os_free(p[i].pixels);
    }
}

/** Copy TexturePixels components with their images.
 *
 * @param dst The destination components
 * @param src The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_texture_pixels_copy(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TexturePixels *d = dst;
    const TexturePixels *s = src;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        int32_t size = s[i].width * s[i].height * (s[i].single_channel ? 1 : 4);
        uint8_t *pixels = s[i].pixels && size > 0 ? ecs_os_memdup(s[i].pixels, size) : NULL;
        ecs_os_free(d[i].pixels);
        d[i] = s[i];
        d[i].pixels = pixels;
    }
}

/** Move TexturePixels components, the source keeps no image.
 *
 * @param dst The destination components
 * @param src The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_texture_pixels_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TexturePixels *d = dst;
    TexturePixels *s = src;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_os_free(d[i].pixels);
        d[i] = s[i];
        s[i].pixels = NULL;
    }
}

/** Forget the textures whose TexturePath or TextureGen is removed; one that keeps the other, a
 * TextureGraph or TexturePixels loads from it instead, keeping its entry. A load of the removed
 * source that no worker took yet is not run.
 *
 * A removed TextureGen, also on deletion of its entity, is marked, so the next update fails the
 * textures derived from it that were not deleted with it and got no source back.
 *
 * @param it The iterator of the observer
 */
static void BoxTextureOnRemove(
    ecs_iter_t *it)
{
    box_textures_t *t = box_textures_get(it->world);
    bool alive = it->other_table && ecs_table_get_type(it->other_table)->count;
    bool is_path = it->event_id == ecs_id(TexturePath);
    ecs_id_t other = is_path ? ecs_id(TextureGen) : ecs_id(TexturePath);
    bool keep = alive && ecs_table_has_id(it->world, it->other_table, other);
    bool graph = alive &&
        ecs_table_has_id(it->world, it->other_table, ecs_id(TextureGraph));
    bool pixels = alive &&
        ecs_table_has_id(it->world, it->other_table, ecs_id(TexturePixels));
    int32_t i;
    if (!t || ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        box_file_watch_clear(it->world, t->watch, e);
        if (graph) {
            *ecs_vec_append_t(NULL, &t->reload, ecs_entity_t) = e;
            continue;
        } else if (keep && is_path) {
            box_texture_gen_mark(it->stage, t, e);
            continue;
        } else if (keep) {
            box_texture_request(it->stage, t, e, ecs_get(it->world, e, TexturePath));
            continue;
        } else if (pixels) {
            *ecs_vec_append_t(NULL, &t->reload, ecs_entity_t) = e;
        } else if (alive) {
            box_texture_forget(it->stage, e);
        }

        box_texture_cancel(it->world, t, e);
    }

    for (i = 0; !is_path && i < it->count; i ++) {
        ecs_map_val_t *deleted = ecs_map_ensure(&t->gen_dirty, it->entities[i]);
        if (!alive && !*deleted) {
            *deleted = (ecs_map_val_t)(uintptr_t)ecs_get_path(it->world, it->entities[i]);
        }
    }

done:
    return;
}

/** Forget the textures whose TextureGraph is removed; one that keeps a TexturePath, a
 * TextureGen or TexturePixels releases its graph and loads from them once the graph is gone.
 *
 * @param it The iterator of the observer
 */
static void BoxTextureGraphOnRemove(
    ecs_iter_t *it)
{
    box_textures_t *t = box_textures_get(it->world);
    bool alive = it->other_table && ecs_table_get_type(it->other_table)->count;
    bool keep = alive && (ecs_table_has_id(it->world, it->other_table, ecs_id(TexturePath)) ||
        ecs_table_has_id(it->world, it->other_table, ecs_id(TextureGen)) ||
        ecs_table_has_id(it->world, it->other_table, ecs_id(TexturePixels)));
    int32_t i;
    if (!t || !alive || ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        box_texture_t *tex = box_texture_entry(t, e);
        if (keep && tex) {
            if (tex->handle && tex->graph_sent) {
                *ecs_vec_append_t(NULL, &t->graph_released, uint32_t) = tex->handle;
            }

            box_texture_graph_clear(t, tex);
            *ecs_vec_append_t(NULL, &t->reload, ecs_entity_t) = e;
            continue;
        }

        box_texture_forget(it->stage, e);
    }

done:
    return;
}

/** Warn that a headless frame stopped waiting for textures.
 *
 * The loads whose result is not applied yet are named while decodes are in flight; without one
 * they only wait for their completion, which runs later in the frame, and are only counted.
 *
 * @param world The world
 * @param decoding Decodes or generations of the group whose work did not finish
 * @param waited Seconds the frame waited
 */
static void box_textures_warn_timeout(
    ecs_world_t *world,
    int32_t decoding,
    double waited)
{
    ecs_strbuf_t names = ECS_STRBUF_INIT;
    int32_t loading = 0, i;
    ecs_iter_t it = ecs_each_id(world, ecs_id(TextureStatus));
    while (ecs_each_next(&it)) {
        const TextureStatus *status = ecs_field(&it, TextureStatus, 0);
        for (i = 0; i < it.count; i ++) {
            if (status[i].state != LoadPending) {
                continue;
            }

            if (decoding && loading < BOX_TEXTURE_WARN_NAMES) {
                const TexturePath *path = ecs_get(world, it.entities[i], TexturePath);
                char *name = ecs_get_path(world, it.entities[i]);
                ecs_strbuf_appendstr(&names, loading ? ", " : " (");
                ecs_strbuf_appendstr(&names, name);
                if (path && path->path) {
                    ecs_strbuf_append(&names, " %s", path->path);
                }

                ecs_os_free(name);
            }

            loading ++;
        }
    }

    if (decoding && loading > BOX_TEXTURE_WARN_NAMES) {
        ecs_strbuf_append(&names, ", %d more", loading - BOX_TEXTURE_WARN_NAMES);
    }

    if (decoding && loading) {
        ecs_strbuf_appendstr(&names, ")");
    }

    char *list = ecs_strbuf_get(&names);
    ecs_warn("headless texture wait timed out after %.1f s: %d decode(s) in flight, "
        "%d job(s) running, %d texture load(s) not applied yet%s", waited, decoding,
        box_jobs_running(world), loading, list ? list : "");
    ecs_os_free(list);
}

/** Compute the texture quality and the sampler anisotropy again when a surface changed, and
 * load the textures again when the quality changed. The surfaces are only looked at after one
 * of them changed.
 *
 * @param world The world
 * @param t The registry
 */
static void box_textures_quality_update(
    ecs_world_t *world,
    box_textures_t *t)
{
    if (box_textures_surfaces_read(world, t, false)) {
        box_textures_reload(world, t);
    }
}

/** Count the entities with a TextureNodePreview, so the previews are only looked at while
 * there are some.
 *
 * @param it The iterator of the observer
 */
static void BoxTexturePreviewCount(
    ecs_iter_t *it)
{
    box_textures_t *t = ecs_is_fini(it->world) ? NULL : box_textures_get(it->world);
    if (t) {
        t->previews += it->event == EcsOnAdd ? it->count : -it->count;
    }
}

/** Load the textures again when the texture quality of the surfaces changed and generate the
 * TextureGens set or removed since the last frame with the textures derived from them.
 *
 * @param it The iterator of the system
 */
static void BoxTextureUpdate(
    ecs_iter_t *it)
{
    box_textures_t *t = box_textures_get(it->world);
    if (t) {
        box_textures_quality_update(it->world, t);
        box_textures_gen_update(it->world, t);
        box_texture_caches_update(t);
    }
}

/* Registers a component under its C type and names it after: the name prefixes cannot produce
 * the name, or would strip the name of the type from the constants of an enum (ChannelR). */
#define BOX_TEXTURE_COMPONENT(world, T, name)\
    ECS_META_COMPONENT(world, T);\
    ecs_set_name(world, ecs_id(T), name)

/** Install the owned hooks of TextureNodeKind, listing the strings of every input and parameter
 * slot so the hooks follow the shape of the struct.
 *
 * @param world The world
 */
static void box_texture_node_kind_hooks(
    ecs_world_t *world)
{
    const TextureNodeKind *kind = NULL;
    int32_t input_count = (int32_t)(sizeof(kind->inputs) / sizeof(kind->inputs[0]));
    int32_t param_count = (int32_t)(sizeof(kind->params) / sizeof(kind->params[0]));
    box_owned_t owned[3 + 2 * BOX_TEXTURE_NODE_INPUTS + BOX_TEXTURE_NODE_PARAMS];
    int32_t count = 0, i;
    ecs_assert(input_count == BOX_TEXTURE_NODE_INPUTS, ECS_INTERNAL_ERROR, NULL);
    ecs_assert(param_count == BOX_TEXTURE_NODE_PARAMS, ECS_INTERNAL_ERROR, NULL);
    owned[count ++] = (box_owned_t)BOX_OWNED_STR(TextureNodeKind, function);
    owned[count ++] = (box_owned_t)BOX_OWNED_STR(TextureNodeKind, texture);
    owned[count ++] = (box_owned_t)BOX_OWNED_STR(TextureNodeKind, array);
    for (i = 0; i < input_count; i ++) {
        ecs_size_t port = (ecs_size_t)offsetof(TextureNodeKind, inputs) +
            ECS_SIZEOF(TextureNodePort) * i;
        owned[count ++] = (box_owned_t){ port + (ecs_size_t)offsetof(TextureNodePort, name) };
        owned[count ++] = (box_owned_t){ port + (ecs_size_t)offsetof(TextureNodePort, value) };
    }

    for (i = 0; i < param_count; i ++) {
        owned[count ++] = (box_owned_t){ (ecs_size_t)offsetof(TextureNodeKind, params) +
            ECS_SIZEOF(TextureNodeParam) * i + (ecs_size_t)offsetof(TextureNodeParam, name) };
    }

    box_types_owned_hooks(world, ecs_id(TextureNodeKind), owned, count);
}

/** Register the components of box.texture. The C types keep their prefixes, the entities do
 * not: box.texture.Path, box.texture.gen.Layer, box.texture.graph.NodeKind, nodes.Noise.
 *
 * TexScalar becomes Scalar and TexturePath becomes Path; the constants of the enums keep their
 * names (DomainPlane, ChannelR).
 *
 * TexCurve is registered as TexCurve and renamed after, because its member type Curve would
 * otherwise resolve to the node itself instead of box.curve.Curve.
 *
 * @param world The world, in the scope of box.texture
 */
static void box_texture_register(
    ecs_world_t *world)
{
    ecs_entity_t module = ecs_get_scope(world);
    ecs_entity_t gen = ecs_entity(world, { .name = "gen" });
    ecs_add_id(world, gen, EcsModule);
    ecs_entity_t graph = ecs_entity(world, { .name = "graph" });
    ecs_add_id(world, graph, EcsModule);
    ecs_entity_t nodes = ecs_entity(world, { .name = "nodes" });
    ecs_add_id(world, nodes, EcsModule);

    ecs_set_scope(world, gen);
    ecs_set_name_prefix(world, "TextureGen");
    ECS_META_COMPONENT(world, TextureGenPattern);
    ECS_META_COMPONENT(world, TextureGenOp);
    ECS_META_COMPONENT(world, TextureGenDistance);
    ECS_META_COMPONENT(world, TextureGenToneOrder);
    ECS_META_COMPONENT(world, TextureGenOutput);
    ECS_META_COMPONENT(world, TextureGenLayer);
    ECS_META_COMPONENT(world, TextureGenKey);
    ecs_set_name_prefix(world, "Tex");
    ECS_COMPONENT_DEFINE(world, TexPalette);
    ECS_COMPONENT_DEFINE(world, TexRescale);
    ECS_COMPONENT_DEFINE(world, TexTiledNoise);
    ECS_COMPONENT_DEFINE(world, TexTiledCells);

    ecs_set_scope(world, graph);
    ecs_set_name_prefix(world, "Tex");
    BOX_TEXTURE_COMPONENT(world, TextureValueType, "ValueType");
    ecs_set_name_prefix(world, NULL);
    BOX_TEXTURE_COMPONENT(world, TextureGraphDomain, "Domain");
    BOX_TEXTURE_COMPONENT(world, TextureGraphFormat, "Format");
    BOX_TEXTURE_COMPONENT(world, TextureGraphWindow, "Window");
    BOX_TEXTURE_COMPONENT(world, TextureGraphCache, "Cache");
    BOX_TEXTURE_COMPONENT(world, TextureGraphFiles, "Files");
    BOX_TEXTURE_COMPONENT(world, TextureNodePort, "Port");
    BOX_TEXTURE_COMPONENT(world, TextureNodeParam, "Param");
    BOX_TEXTURE_COMPONENT(world, TextureNodeKind, "NodeKind");
    ecs_add_id(world, ecs_id(TextureNodeKind), RuntimeState);
    BOX_TEXTURE_COMPONENT(world, TextureNodePreview, "Preview");
    BOX_TEXTURE_COMPONENT(world, TextureNodePreviewStatus, "PreviewStatus");
    ecs_add_id(world, ecs_id(TextureNodePreviewStatus), RuntimeState);
    BOX_TEXTURE_COMPONENT(world, TextureGraphStats, "Stats");
    ecs_add_id(world, ecs_id(TextureGraphStats), RuntimeState);

    ecs_set_scope(world, nodes);
    ecs_set_name_prefix(world, "Tex");
    ECS_META_COMPONENT(world, TexConstant);
    ECS_META_COMPONENT(world, TexCoords);
    ECS_META_COMPONENT(world, TexCenter);
    ECS_META_COMPONENT(world, TexAdd);
    ECS_META_COMPONENT(world, TexSubtract);
    ECS_META_COMPONENT(world, TexMultiply);
    ECS_META_COMPONENT(world, TexDivide);
    ECS_META_COMPONENT(world, TexMin);
    ECS_META_COMPONENT(world, TexMax);
    ECS_META_COMPONENT(world, TexPower);
    ECS_META_COMPONENT(world, TexDot);
    ECS_META_COMPONENT(world, TexCross);
    ECS_META_COMPONENT(world, TexMix);
    ECS_META_COMPONENT(world, TexClamp);
    ECS_META_COMPONENT(world, TexStep);
    ECS_META_COMPONENT(world, TexSmoothstep);
    ECS_META_COMPONENT(world, TexAbs);
    ECS_META_COMPONENT(world, TexNegate);
    ECS_META_COMPONENT(world, TexFloor);
    ECS_META_COMPONENT(world, TexFract);
    ECS_META_COMPONENT(world, TexSin);
    ECS_META_COMPONENT(world, TexCos);
    ECS_META_COMPONENT(world, TexLength);
    ECS_META_COMPONENT(world, TexNormalize);
    ECS_META_COMPONENT(world, TexRemap);
    BOX_TEXTURE_COMPONENT(world, TextureNoiseFractal, "NoiseFractal");
    ECS_META_COMPONENT(world, TexNoise);
    BOX_TEXTURE_COMPONENT(world, TextureCellsDistance, "CellsDistance");
    ECS_META_COMPONENT(world, TexCells);
    ECS_META_COMPONENT(world, TexRipples);
    ECS_META_COMPONENT(world, TexBlocks);
    BOX_TEXTURE_COMPONENT(world, TextureRubbleOutput, "RubbleOutput");
    ECS_META_COMPONENT(world, TexRubble);
    ECS_META_COMPONENT(world, TexHash);
    BOX_TEXTURE_COMPONENT(world, TextureChannel, "Channel");
    ECS_META_COMPONENT(world, TexSplit);
    ECS_META_COMPONENT(world, TexCombine);
    ECS_META_COMPONENT(world, TexWarp);
    ECS_META_COMPONENT(world, TexTransform);
    ECS_META_COMPONENT(world, TexTime);
    ECS_META_COMPONENT(world, TexSplat);
    BOX_TEXTURE_COMPONENT(world, TextureAddress, "Address");
    ECS_META_COMPONENT(world, TexImage);
    ECS_META_COMPONENT(world, TexLut);
    ECS_META_COMPONENT(world, TexRamp);
    ecs_set_name_prefix(world, NULL);
    BOX_TEXTURE_COMPONENT(world, TexCurve, "Curve");
    ecs_set_name_prefix(world, "Tex");
    ECS_META_COMPONENT(world, TexBlur);
    ECS_META_COMPONENT(world, TexDistance);
    ECS_META_COMPONENT(world, TexNormal);
    ECS_META_COMPONENT(world, TexSlope);
    ECS_META_COMPONENT(world, TexGradient);
    ECS_META_COMPONENT(world, TexCurvature);
    ECS_META_COMPONENT(world, TexFlow);
    ECS_META_COMPONENT(world, TexErosion);
    ECS_META_COMPONENT(world, TexTransmittance);
    BOX_TEXTURE_COMPONENT(world, TextureFootprintKind, "FootprintKind");
    BOX_TEXTURE_COMPONENT(world, TextureFootprintProfile, "FootprintProfile");
    ECS_META_COMPONENT(world, TexFootprintShape);
    ECS_META_COMPONENT(world, TexFootprint);
    ECS_META_COMPONENT(world, TexWindShadow);
    BOX_TEXTURE_COMPONENT(world, TextureShapeKind, "ShapeKind");
    ECS_META_COMPONENT(world, TexAreaDistance);
    ECS_META_COMPONENT(world, TexPathValue);

    ecs_set_scope(world, module);
    ecs_set_name_prefix(world, "Texture");
    ECS_META_COMPONENT(world, Texture);
    ecs_add_id(world, ecs_id(Texture), RuntimeState);
    ECS_META_COMPONENT(world, TexturePath);
    ECS_META_COMPONENT(world, TextureGen);
    ECS_META_COMPONENT(world, TextureGraph);
    ECS_COMPONENT_DEFINE(world, TextureStatus);
    box_types_load_status(world, ecs_id(TextureStatus));
    ECS_META_COMPONENT(world, TextureReadbackFormat);
    ECS_META_COMPONENT(world, TextureReadback);
    ECS_META_COMPONENT(world, TextureReadbackStatus);
    ecs_add_id(world, ecs_id(TextureReadbackStatus), RuntimeState);
    ECS_COMPONENT_DEFINE(world, TextureRegistry);
    ECS_COMPONENT_DEFINE(world, TexturePixels);
    ecs_set_name_prefix(world, NULL);
}

/** Construct the texture components with their defaults.
 *
 * @param world The world
 */
static void box_texture_defaults(
    ecs_world_t *world)
{
    box_types_default(world, TextureGen, {
        .strength = 1
    });
    box_types_default(world, TexCoords, { .scale = 1 });
    box_types_default(world, TexTime, { .scale = 1 });
    box_types_default(world, TexTransform, {
        .scale[0] = 1,
        .scale[1] = 1,
        .scale[2] = 1
    });
    box_types_default(world, TexNormal, {
        .strength = 1
    });
    box_types_default(world, TexSlope, {
        .strength = 1
    });
    box_types_default(world, TexGradient, {
        .strength = 1
    });
    box_types_default(world, TexCurvature, {
        .strength = 1,
        .radius = 1
    });
    box_types_default(world, TexFlow, {
        .length_value = 1
    });
    box_types_default(world, TexErosion, {
        .frequency = 4,
        .octaves = 5,
        .lacunarity = 2,
        .gain = 0.5f,
        .scale = 1,
        .branch = 1
    });
    box_types_default(world, TexTransmittance, {
        .steps = 64
    });
    box_types_default(world, TexNoise, {
        .frequency = 4,
        .octaves = 1,
        .lacunarity = 2,
        .gain = 0.5f,
        .offset = 1,
        .channels = 1
    });
    box_types_default(world, TexBlocks, {
        .courses = 8,
        .per_course = 4,
        .softness = -1
    });
    box_types_default(world, TexRubble, {
        .courses = 6,
        .per_course = 4
    });
    box_types_default(world, TexCells, {
        .count = 64,
        .jitter = 1,
        .edge = 0.25f
    });
    box_types_default(world, TexFootprint, {
        .slice = 1,
        .min_size = 0.5f,
        .range = 64
    });
    box_types_default(world, TexAreaDistance, {
        .range = 64
    });
    box_types_default(world, TexPathValue, {
        .range = 64
    });
    box_types_default(world, TexWindShadow, {
        .direction = {1, 0},
        .angle_min = 5,
        .angle_max = 15,
        .length_min = 1.5f,
        .length_max = 4.5f,
        .taper = 0.3f,
        .reach = 64,
        .height_min = 1,
        .windward = 0.6f,
        .windward_reach = 8
    });
    box_types_default(world, TexRipples, {
        .count = 64,
        .speed = 1,
        .lifetime = 1,
        .width = 0.15f,
        .density_value = 1
    });
}

void BoxTextureImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxTexture);
    ECS_IMPORT(world, BoxTask);
    ECS_IMPORT(world, BoxTypes);
    ECS_IMPORT(world, BoxSurface);
    ECS_IMPORT(world, BoxApp);
    ECS_IMPORT(world, BoxJobs);
    ECS_IMPORT(world, BoxCurve);

    box_texture_register(world);
    ECS_COMPONENT_DEFINE(world, TextureEntry);
    ecs_add_pair(world, ecs_id(TextureEntry), EcsOnInstantiate, EcsDontInherit);
    ecs_set_hooks(world, TextureEntry, {
        .ctor = box_texture_entry_ctor,
        .dtor = box_texture_entry_dtor,
        .copy = box_texture_entry_copy,
        .move = box_texture_entry_move,
        .move_ctor = box_texture_entry_move_ctor,
        .on_add = box_texture_entry_on_add,
        .on_remove = box_texture_entry_on_remove
    });
    ecs_add_pair(world, ecs_id(TexturePath), EcsWith, ecs_id(TextureEntry));
    ecs_add_pair(world, ecs_id(TextureGen), EcsWith, ecs_id(TextureEntry));
    ecs_add_pair(world, ecs_id(TextureGraph), EcsWith, ecs_id(TextureEntry));
    ecs_add_pair(world, ecs_id(TexturePixels), EcsWith, ecs_id(TextureEntry));
    box_render_texture_observers(world);
    box_render_texture_previews_import(world);
    box_owned_hooks(world, TexturePath, BOX_OWNED_STR(TexturePath, path));
    box_owned_hooks(world, TextureGen, BOX_OWNED_VEC(TextureGen, layers, TextureGenLayer),
        BOX_OWNED_VEC(TextureGen, colors, TextureGenKey),
        BOX_OWNED_VEC(TextureGen, palette, rgb));
    box_owned_hooks(world, TexRamp, BOX_OWNED_VEC(TexRamp, keys, TextureGenKey));
    box_owned_hooks(world, TexCurve, BOX_OWNED_CURVE(TexCurve, curve));
    box_owned_hooks(world, TexFootprint,
        BOX_OWNED_VEC(TexFootprint, shapes, TexFootprintShape));
    box_owned_hooks(world, TexAreaDistance, BOX_OWNED_VEC(TexAreaDistance, points, vec2),
        BOX_OWNED_VEC(TexAreaDistance, scales, float));
    box_owned_hooks(world, TexPathValue, BOX_OWNED_VEC(TexPathValue, points, vec3));
    box_texture_defaults(world);
    box_owned_hooks(world, TextureNodePort, BOX_OWNED_STR(TextureNodePort, name),
        BOX_OWNED_STR(TextureNodePort, value));
    box_owned_hooks(world, TextureNodeParam, BOX_OWNED_STR(TextureNodeParam, name));
    box_texture_node_kind_hooks(world);
    box_owned_hooks(world, TextureNodePreviewStatus,
        BOX_OWNED_STR(TextureNodePreviewStatus, png));

    ecs_set_hooks(world, TexturePixels, {
        .ctor = flecs_default_ctor,
        .dtor = box_texture_pixels_dtor,
        .copy = box_texture_pixels_copy,
        .move = box_texture_pixels_move
    });
    box_state_hooks(world, TextureRegistry, box_textures_free);

    box_texture_decode_init();
    box_textures_t *t = ecs_os_calloc_t(box_textures_t);
    t->world = world;
    ecs_vec_init_t(NULL, &t->queued, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &t->released, uint32_t, 0);
    ecs_vec_init_t(NULL, &t->free_handles, uint32_t, 0);
    ecs_map_init(&t->gen_dirty, NULL);
    ecs_vec_init_t(NULL, &t->readback_dirty, ecs_entity_t, 0);
    ecs_map_init(&t->handles, NULL);
    box_texture_caches_init(t);
    t->next_handle = 1;
    t->entries = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Entries" }),
        .terms = {{ .id = ecs_id(TextureEntry), .inout = EcsIn }},
        .cache_kind = EcsQueryCacheAuto
    });
    t->gen_query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Gens" }),
        .terms = {{ .id = ecs_id(TextureGen), .inout = EcsIn }},
        .cache_kind = EcsQueryCacheAuto
    });
    t->surfaces = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Surfaces" }),
        .terms = {{ .id = ecs_id(Surface), .inout = EcsIn }},
        .cache_kind = EcsQueryCacheAuto,
        .flags = EcsQueryDetectChanges
    });
    t->watch = box_file_watch_kind(world, "texture", box_texture_changed, NULL);
    t->loads = box_job_group_init(world, &(box_job_group_desc_t){
        .name = "texture",
        .task = BOX_TASK_TEXTURES,
        .blocking = true,
        .headless_wait = BOX_TEXTURE_HEADLESS_WAIT,
        .warn = box_textures_warn_timeout,
        .watch = t->watch
    });
    t->gens = box_job_group_init(world, &(box_job_group_desc_t){
        .name = "texture",
        .task = BOX_TASK_TEXTURE_GEN,
        .blocking = true,
        .headless_wait = BOX_TEXTURE_HEADLESS_WAIT,
        .warn = box_textures_warn_timeout,
        .requests = t->loads
    });
    t->cache_writes = box_job_group_init(world, &(box_job_group_desc_t){
        .name = "texture cache"
    });
    ecs_singleton_ensure(world, TextureRegistry)->textures = t;
    box_texture_graphs_init(world, t);
    box_texture_readbacks_init(world, t);
    ecs_entity_t module = ecs_get_scope(world);
    ecs_entity_t gen = ecs_lookup_child(world, module, "gen");
    ecs_entity_t graph = ecs_lookup_child(world, module, "graph");

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnSet" }),
        .query.terms = {{ .id = ecs_id(TexturePath) }},
        .events = { EcsOnSet },
        .callback = BoxTextureOnSet
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnRemove" }),
        .query.terms = {{ .id = ecs_id(TexturePath) }},
        .events = { EcsOnRemove },
        .callback = BoxTextureOnRemove
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnSet", .parent = gen }),
        .query.terms = {{ .id = ecs_id(TextureGen) }},
        .events = { EcsOnSet },
        .callback = BoxTextureGenOnSet
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "PixelsOnSet" }),
        .query.terms = {{ .id = ecs_id(TexturePixels) }},
        .events = { EcsOnSet },
        .callback = BoxTextureOnSet
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "PixelsOnRemove" }),
        .query.terms = {{ .id = ecs_id(TexturePixels) }},
        .events = { EcsOnRemove },
        .callback = BoxTexturePixelsOnRemove
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnRemove", .parent = gen }),
        .query.terms = {{ .id = ecs_id(TextureGen) }},
        .events = { EcsOnRemove },
        .callback = BoxTextureOnRemove
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnSet", .parent = graph }),
        .query.terms = {{ .id = ecs_id(TextureGraph) }},
        .events = { EcsOnSet },
        .callback = BoxTextureOnSet
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnRemove", .parent = graph }),
        .query.terms = {{ .id = ecs_id(TextureGraph) }},
        .events = { EcsOnRemove },
        .callback = BoxTextureGraphOnRemove
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "PreviewCount", .parent = graph }),
        .query.terms = {{ .id = ecs_id(TextureNodePreview), .src.id = EcsSelf }},
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = { EcsOnAdd, EcsOnRemove },
        .callback = BoxTexturePreviewCount
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Update" }),
        .phase = EcsPreFrame,
        .run = BoxTextureUpdate
    });
}
