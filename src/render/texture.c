/**
 * @file render/texture.c
 * @brief Sends the images box.texture decoded to the backend and picks the sampler anisotropy.
 *
 * A texture gets a backend handle with its first image; a removed texture releases it. The
 * pixels stay after they are in a packet, so a new backend gets every image in its first one.
 * A texture entity a surface renders into resolves to the image of the target of the surface.
 *
 * The compiled graph of a TextureGraph goes to the handle of its texture, after its node kinds.
 * The GPU backend evaluates it into the image of the handle and reports the outcome, which
 * writes Texture and TextureStatus.
 */

#include "render.h"
#include "textures.h"
#include "packet_texture_graph.h"
#include "../texture/texture.h"

/** State of the texture extract */
typedef struct box_render_textures_t {
    int32_t generation;         /**< Generation of the packets the state was sent with */
    uint32_t bind_serial;       /**< bind_serial of the registry at the last pass over the graphs
                                 *   that sample textures */
    uint32_t target_serial;     /**< Serial of the texture targets at that pass */
    int32_t target_live;        /**< Texture targets set at that pass */
} box_render_textures_t;

/** Singleton with the texture entities surfaces render into */
typedef struct RenderTargetTextures {
    ecs_map_t *targets;     /**< Texture entity to the epoch it was last set in, in the high
                             *   half, and its target handle */
    uint32_t epoch;         /**< Bumped by every clear: an entry of another epoch is not set */
    int32_t live;           /**< Entries set in the epoch */
    uint32_t serial;        /**< Bumped when an entry is set that was not set in the previous
                             *   epoch or that had another handle */
} RenderTargetTextures;

static ECS_COMPONENT_DECLARE(RenderTargetTextures);

/** Singleton with the texture graph readbacks that are not of a copy or a preview */
typedef struct RenderTextureReads {
    ecs_vec_t *reads;       /**< box_render_texture_read_t, for box_render_texture_graph_reads */
} RenderTextureReads;

static ECS_COMPONENT_DECLARE(RenderTextureReads);

/** Free the readbacks no caller took.
 *
 * @param ptr The ecs_vec_t of box_render_texture_read_t
 */
static void box_render_texture_reads_free(
    void *ptr)
{
    ecs_vec_t *reads = ptr;
    int32_t i;
    for (i = 0; i < ecs_vec_count(reads); i ++) {
        ecs_os_free(ecs_vec_get_t(reads, box_render_texture_read_t, i)->texels);
    }

    ecs_vec_fini_t(NULL, reads, box_render_texture_read_t);
    ecs_os_free(reads);
}

/** Free the maps of the singletons.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_render_target_textures_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    RenderTargetTextures *values = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        if (values[i].targets) {
            ecs_map_fini(values[i].targets);
            ecs_os_free(values[i].targets);
        }
    }
}

/** Move the maps of the singletons.
 *
 * @param dst The destination components
 * @param src The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_render_target_textures_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    RenderTargetTextures *d = dst;
    RenderTargetTextures *s = src;
    int32_t i;
    for (i = 0; i < count; i ++) {
        if (d[i].targets != s[i].targets) {
            box_render_target_textures_dtor(&d[i], 1, ti);
        }

        d[i] = s[i];
        s[i].targets = NULL;
    }
}

/** Get the texture entities surfaces render into.
 *
 * @param world The world
 * @return The singleton, NULL when box.render is not imported
 */
static RenderTargetTextures* box_render_target_textures(
    const ecs_world_t *world)
{
    const RenderTargetTextures *t = ecs_id(RenderTargetTextures)
        ? ecs_singleton_get(world, RenderTargetTextures)
        : NULL;

    return t && t->targets ? ECS_CONST_CAST(RenderTargetTextures*, t) : NULL;
}

void box_render_texture_targets_clear(
    ecs_world_t *world)
{
    RenderTargetTextures *t = box_render_target_textures(world);
    if (!t) {
        goto done;
    }

    if (ecs_map_count(t->targets) > 4 * t->live + 64) {
        ecs_map_clear(t->targets);
    }

    t->epoch ++;
    t->live = 0;
done:
    return;
}

void box_render_texture_target(
    ecs_world_t *world,
    ecs_entity_t texture,
    uint32_t target)
{
    RenderTargetTextures *t = box_render_target_textures(world);
    if (t && texture && target) {
        ecs_map_val_t *val = ecs_map_ensure(t->targets, texture);
        uint32_t epoch = (uint32_t)(*val >> 32), handle = (uint32_t)*val;
        if (epoch != t->epoch) {
            t->live ++;
            t->serial += epoch != t->epoch - 1 || handle != target;
        } else {
            t->serial += handle != target;
        }

        *val = ((ecs_map_val_t)t->epoch << 32) | target;
    }
}

uint64_t box_render_texture_targets_serial(
    const ecs_world_t *world)
{
    const RenderTargetTextures *t = box_render_target_textures(world);

    return t ? ((uint64_t)t->serial << 32) | (uint32_t)t->live : 0;
}

uint32_t box_render_texture_target_handle(
    const ecs_world_t *world,
    ecs_entity_t texture)
{
    const RenderTargetTextures *t = box_render_target_textures(world);
    const ecs_map_val_t *target = t && texture ? ecs_map_get(t->targets, texture) : NULL;

    return target && (uint32_t)(*target >> 32) == t->epoch
        ? BOX_RENDER_TEXTURE_TARGET | (uint32_t)*target : 0;
}

/** Get the bytes of the image of a texture: four per pixel, one for a single channel image, or
 * the texels of the format of its graph for the image of a graph read from its file.
 *
 * @param tex The texture
 * @return Bytes of its pixels
 */
static uint32_t box_render_texture_size(
    const box_texture_t *tex)
{
    uint32_t texel = tex->graph_cached && tex->graph
        ? (uint32_t)box_texture_graph_texel_size(tex->graph->format)
        : tex->single_channel ? 1u : 4u;

    return (uint32_t)tex->width * (uint32_t)tex->height * texel;
}

/** Give a texture a backend handle on first use, a released one when there is one.
 *
 * @param t The registry
 * @param tex The texture
 */
static void box_render_texture_handle_of(
    box_textures_t *t,
    box_texture_t *tex)
{
    if (!tex->handle && ecs_vec_count(&t->free_handles)) {
        tex->handle = *ecs_vec_last_t(&t->free_handles, uint32_t);
        ecs_vec_remove_last(&t->free_handles);
    } else if (!tex->handle) {
        tex->handle = t->next_handle ++;
    } else {
        goto done;
    }

    *ecs_map_ensure(&t->handles, tex->handle) = tex->entity;
    t->bind_serial ++;
done:
    return;
}

/** Send the node kinds with a WGSL function the backend does not have.
 *
 * @param world The world
 * @param p The packet
 * @param t The registry
 */
static void box_render_texture_kinds_send(
    ecs_world_t *world,
    box_render_packet_t *p,
    box_textures_t *t)
{
    int32_t id, i, count = box_graph_kinds_count(&t->node_kinds);
    for (id = 1; id <= count; id ++) {
        box_texture_node_kind_t *kind = box_texture_node_kind(t, id);
        if (kind->sent || !kind->function) {
            continue;
        }

        uint32_t function_size = (uint32_t)ecs_os_strlen(kind->function) + 1;
        const char *source = box_texture_node_kind_source(world, t, kind);
        uint32_t source_size = (uint32_t)ecs_os_strlen(source) + 1;
        box_render_texture_node_kind_t *desc = box_render_packet_resource(p,
            BOX_RENDER_TEXTURE_NODE_KIND, BOX_RENDER_CREATE, (uint32_t)id,
            (uint32_t)sizeof(box_render_texture_node_kind_t) + function_size + source_size);
        ecs_os_memset_t(desc, 0, box_render_texture_node_kind_t);
        desc->output = (uint32_t)kind->output;
        desc->input_count = (uint32_t)kind->input_count;
        for (i = 0; i < kind->input_count; i ++) {
            desc->input_types[i] = (uint32_t)kind->inputs[i].type;
            if (kind->inputs[i].coords && !kind->inputs[i].value) {
                desc->coords_inputs |= 1u << i;
            }
        }

        desc->param_size = (uint32_t)kind->param_size;
        desc->flags = kind->flags;
        desc->passes = (uint32_t)kind->passes;
        desc->function_size = function_size;
        desc->source_size = source_size;
        ecs_os_memcpy((char*)(desc + 1), kind->function, (ecs_size_t)function_size);
        ecs_os_memcpy((char*)(desc + 1) + function_size, source,
            (ecs_size_t)source_size);
        kind->sent = true;
    }
}

/** Get the backend handle of the image of a texture a graph samples: the target of the
 * surface that renders into it, else the handle of its entry.
 *
 * @param world The world
 * @param t The registry
 * @param e The texture entity
 * @return The handle, 0 while it has none
 */
static uint32_t box_render_texture_graph_source(
    const ecs_world_t *world,
    const box_textures_t *t,
    ecs_entity_t e)
{
    uint32_t result = box_render_texture_target_handle(world, e);
    const box_texture_t *tex = result ? NULL
        : box_texture_entry(t, e);

    return tex ? tex->handle : result;
}

/** Send the compiled graph of a texture, which the backend evaluates into its image, with the
 * handles of the textures it samples now.
 *
 * The outcome of a graph the GPU backend did not report yet is awaited: it reports a serial of
 * a graph once, so a graph sent again with the same serial has none to wait for.
 *
 * @param world The world
 * @param p The packet
 * @param t The registry
 * @param tex The texture
 * @param gpu The GPU backend renders the world
 */
static void box_render_texture_graph_send(
    const ecs_world_t *world,
    box_render_packet_t *p,
    box_textures_t *t,
    box_texture_t *tex,
    bool gpu)
{
    box_texture_graph_t *graph = tex->graph;
    int32_t i, j;
    uint32_t nodes = (uint32_t)graph->node_count * (uint32_t)sizeof(
        box_render_texture_graph_node_t);
    uint32_t textures = (uint32_t)graph->texture_count * (uint32_t)sizeof(
        box_render_texture_graph_texture_t);
    bool prepare = !tex->entity;
    if (!prepare) {
        box_render_texture_handle_of(t, tex);
    }

    box_render_texture_graph_t *desc = box_render_packet_resource(p,
        BOX_RENDER_TEXTURE_GRAPH, prepare ? BOX_RENDER_PREPARE : BOX_RENDER_CREATE, tex->handle,
        (uint32_t)sizeof(box_render_texture_graph_t) + nodes + (uint32_t)graph->param_size +
        textures);
    desc->width = (uint32_t)graph->width;
    desc->height = (uint32_t)graph->height;
    desc->domain = (uint32_t)graph->domain;
    ecs_os_memcpy(desc->region, graph->region, ECS_SIZEOF(desc->region));
    desc->origin[0] = graph->origin[0];
    desc->origin[1] = graph->origin[1];
    desc->spacing[0] = graph->spacing[0];
    desc->spacing[1] = graph->spacing[1];
    desc->apron = (uint32_t)graph->apron;
    desc->format = (uint32_t)graph->format;
    desc->base_only = tex->base_only;
    desc->node_count = (uint32_t)graph->node_count;
    desc->param_size = (uint32_t)graph->param_size;
    desc->structure_hash = graph->structure_hash;
    desc->param_hash = graph->param_hash;
    desc->serial = tex->graph_serial;
    desc->rate = graph->rate;
    desc->interpolate = graph->interpolate ? 1u : 0u;
    desc->priority = graph->priority;
    desc->texture_count = (uint32_t)graph->texture_count;
    box_render_texture_graph_node_t *out = (box_render_texture_graph_node_t*)(desc + 1);
    for (i = 0; i < graph->node_count; i ++) {
        const box_texture_graph_node_t *node = &graph->nodes[i];
        out[i].kind = (uint32_t)node->kind;
        out[i].output = (uint32_t)node->output;
        for (j = 0; j < BOX_TEXTURE_NODE_INPUTS; j ++) {
            out[i].inputs[j] = node->inputs[j];
        }

        out[i].params = (uint32_t)node->params;
        out[i].param_size = (uint32_t)node->param_size;
        out[i].texture = node->texture;
        out[i].window = (uint32_t)node->window;
        out[i].param_hash = node->param_hash;
    }

    if (graph->param_size) {
        ecs_os_memcpy((uint8_t*)(out + graph->node_count), graph->params, graph->param_size);
    }

    box_render_texture_graph_texture_t *bound = (box_render_texture_graph_texture_t*)(
        (uint8_t*)(out + graph->node_count) + graph->param_size);
    for (i = 0; i < graph->texture_count; i ++) {
        box_texture_graph_texture_t *src = &graph->textures[i];
        src->handle = prepare ? 0 : box_render_texture_graph_source(world, t, src->entity);
        bound[i].handle = src->handle;
        bound[i].flags = src->linear ? BOX_RENDER_TEXTURE_GRAPH_LINEAR : 0u;
    }

    tex->graph_sent = true;
    if (gpu && tex->graph_outcome != tex->graph_serial && !tex->graph_awaited) {
        tex->graph_awaited = true;
        t->graph_awaited ++;
    }
}

/** Queue the sent graphs again whose sampled textures got another backend handle, such as a
 * texture whose first image went to the backend after the graph, so the backend binds it.
 *
 * Only the graphs that sample textures are looked at, and only after a texture got or lost its
 * handle or the textures surfaces render into changed.
 *
 * @param world The world
 * @param state The state of the extract
 * @param t The registry
 */
static void box_render_texture_graphs_rebind(
    const ecs_world_t *world,
    box_render_textures_t *state,
    box_textures_t *t)
{
    const RenderTargetTextures *targets = box_render_target_textures(world);
    uint32_t target_serial = targets ? targets->serial : 0;
    int32_t target_live = targets ? targets->live : 0;
    int32_t i, j, kept = 0, count = ecs_vec_count(&t->graph_sampling);
    ecs_entity_t *sampling = ecs_vec_first(&t->graph_sampling);
    if (state->bind_serial == t->bind_serial && state->target_serial == target_serial &&
        state->target_live == target_live)
    {
        goto done;
    }

    state->bind_serial = t->bind_serial;
    state->target_serial = target_serial;
    state->target_live = target_live;
    if (!count) {
        goto done;
    }

    for (i = 0; i < count; i ++) {
        box_texture_t *tex = box_texture_entry(t, sampling[i]);
        if (tex) {
            tex->graph_sampling = false;
        }
    }

    for (i = 0; i < count; i ++) {
        box_texture_t *tex = box_texture_entry(t, sampling[i]);
        bool changed = false;
        if (!tex || tex->graph_sampling || !tex->graph || !tex->graph->texture_count) {
            continue;
        }

        tex->graph_sampling = true;
        sampling[kept ++] = sampling[i];
        if (!tex->graph_sent || tex->graph_queued) {
            continue;
        }

        for (j = 0; j < tex->graph->texture_count && !changed; j ++) {
            const box_texture_graph_texture_t *src = &tex->graph->textures[j];
            changed = src->handle != box_render_texture_graph_source(world, t, src->entity);
        }

        if (changed) {
            tex->graph_queued = true;
            *ecs_vec_append_t(NULL, &t->graph_queued, ecs_entity_t) = tex->entity;
        }
    }

    ecs_vec_set_count_t(NULL, &t->graph_sampling, ecs_entity_t, kept);
done:
    return;
}

/** Destroy the graphs of removed textures, before their images are destroyed.
 *
 * @param p The packet
 * @param t The registry
 */
static void box_render_texture_graphs_release(
    box_render_packet_t *p,
    box_textures_t *t)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&t->graph_released); i ++) {
        uint32_t handle = *ecs_vec_get_t(&t->graph_released, uint32_t, i);
        box_render_packet_resource(p, BOX_RENDER_TEXTURE_GRAPH, BOX_RENDER_DESTROY, handle, 0);
    }

    ecs_vec_clear(&t->graph_released);
}

/** Send the queued graphs, after the node kinds the backend does not have, giving them their
 * handles first so a graph that samples another one in the queue binds it. Without a graph
 * to send no kind is sent, so a world without graphs sends nothing.
 *
 * @param world The world
 * @param state The state of the extract
 * @param p The packet
 * @param t The registry
 */
static void box_render_texture_graphs_send(
    ecs_world_t *world,
    box_render_textures_t *state,
    box_render_packet_t *p,
    box_textures_t *t)
{
    int32_t i, count;
    ecs_entity_t *queued;
    bool gpu = false;
    box_render_texture_graphs_rebind(world, state, t);
    count = ecs_vec_count(&t->graph_queued);
    queued = ecs_vec_first(&t->graph_queued);
    if (count || ecs_vec_count(&t->graph_programs)) {
        box_render_texture_kinds_send(world, p, t);
        gpu = box_render_gpu(world) != NULL;
    }

    for (i = 0; i < count; i ++) {
        box_texture_t *tex = box_texture_entry(t, queued[i]);
        if (tex && tex->graph_queued && tex->graph) {
            box_render_texture_handle_of(t, tex);
        }
    }

    for (i = 0; i < count; i ++) {
        box_texture_t *tex = box_texture_entry(t, queued[i]);
        if (tex && tex->graph_queued && tex->graph) {
            box_render_texture_graph_send(world, p, t, tex, gpu);
        }

        if (tex) {
            tex->graph_queued = false;
        }
    }

    for (i = 0; i < ecs_vec_count(&t->graph_programs); i ++) {
        box_texture_graph_t *graph = *ecs_vec_get_t(&t->graph_programs, box_texture_graph_t*, i);
        box_render_texture_graph_send(world, p, t, &(box_texture_t){ .graph = graph }, false);
        box_texture_graph_free(graph);
    }

    ecs_vec_clear(&t->graph_programs);
    ecs_vec_clear(&t->graph_queued);
}

/** Find the texture whose graph went to the backend under a handle.
 *
 * @param t The registry
 * @param handle The texture handle
 * @return The texture, NULL when no texture with a graph has the handle
 */
static box_texture_t* box_render_texture_graph_of(
    box_textures_t *t,
    uint32_t handle)
{
    ecs_map_val_t *e = handle ? ecs_map_get(&t->handles, handle) : NULL;
    box_texture_t *result = e ? box_texture_entry(t, (ecs_entity_t)*e) : NULL;

    return result && result->graph ? result : NULL;
}

/** Request the readback of the image of a graph the backend evaluated, to write it to the file
 * of the graph.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param tex The texture, whose graph the backend has
 */
static void box_render_texture_cache_read(
    ecs_world_t *world,
    box_textures_t *t,
    box_texture_t *tex)
{
    uint32_t ticket;
    t->cache_ticket = (t->cache_ticket + 1) & ~BOX_RENDER_READBACK_TICKET_MASK;
    t->cache_ticket = t->cache_ticket ? t->cache_ticket : 1;
    ticket = BOX_RENDER_CACHE_TICKET | t->cache_ticket;
    tex->cache->write = false;
    if (box_render_gpu_texture_graph_read(world, tex->handle, -1, ticket)) {
        tex->cache->ticket = ticket;
    }
}

/** Apply an outcome of the GPU backend to the texture of its graph, unless a newer graph was
 * taken since: the first evaluation writes Texture and makes the texture ready with the next
 * revision, a failure fails it with the error and the node it came from.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param r The outcome
 */
static void box_render_texture_graph_outcome(
    ecs_world_t *world,
    box_textures_t *t,
    const box_render_texture_graph_result_t *r)
{
    box_texture_t *tex = box_render_texture_graph_of(t, r->handle);
    int32_t revision;
    if (!tex || tex->graph_serial != r->serial) {
        goto done;
    }

    tex->graph_outcome = r->serial;
    if (tex->graph_awaited) {
        tex->graph_awaited = false;
        t->graph_awaited --;
    }

    if (!ecs_is_alive(world, tex->entity)) {
        goto done;
    }

    tex->graph_pending = false;
    revision = box_texture_revision(world, tex->entity);
    if (r->error) {
        char *name = ecs_get_path(world, tex->entity);
        const box_texture_graph_t *graph = tex->graph;
        ecs_entity_t node = r->node >= 0 && r->node < graph->node_count
            ? graph->nodes[r->node].entity : 0;
        char *node_name = node && ecs_is_alive(world, node) ? ecs_get_path(world, node) : NULL;
        char *error = node_name
            ? flecs_asprintf("texture graph '%s': node '%s': %s", name, node_name, r->error)
            : flecs_asprintf("texture graph '%s': %s", name, r->error);
        ecs_err("%s", error);
        box_texture_status(world, tex->entity, LoadFailed, revision, error);
        ecs_os_free(error);
        ecs_os_free(node_name);
        ecs_os_free(name);
        goto done;
    }

    t->bind_serial += !tex->sent;
    tex->sent = true;
    tex->revision ++;
    box_texture_readback_touch(t, tex->entity);
    ecs_set(world, tex->entity, Texture, {
        .width = tex->graph->width, .height = tex->graph->height });
    box_texture_status(world, tex->entity, LoadReady, revision + 1, NULL);
    if (tex->cache && tex->cache->write) {
        box_render_texture_cache_read(world, t, tex);
    }

done:
    return;
}

/** Apply the outcomes of the graphs the GPU backend evaluated or failed. They are only taken
 * from the backend while the outcome of a graph is awaited.
 *
 * @param world The world or a stage
 * @param t The registry
 */
static void box_render_texture_graph_outcomes(
    ecs_world_t *world,
    box_textures_t *t)
{
    ecs_vec_t results;
    int32_t i;
    if (t->graph_awaited <= 0) {
        goto done;
    }

    ecs_vec_init_t(NULL, &results, box_render_texture_graph_result_t, 0);
    box_render_gpu_texture_graph_results(world, &results);
    for (i = 0; i < ecs_vec_count(&results); i ++) {
        box_render_texture_graph_result_t *r = ecs_vec_get_t(
            &results, box_render_texture_graph_result_t, i);
        box_render_texture_graph_outcome(world, t, r);
        ecs_os_free(r->error);
    }

    ecs_vec_fini_t(NULL, &results, box_render_texture_graph_result_t);
done:
    return;
}

bool box_render_texture_graph_read(
    ecs_world_t *world,
    ecs_entity_t texture,
    ecs_entity_t node,
    uint32_t ticket)
{
    box_textures_t *t = box_textures_get(world);
    box_texture_t *tex = t && texture
        ? box_texture_entry(t, texture)
        : NULL;
    int32_t i, index = -1;
    bool result = false;
    if (tex && tex->graph_cached) {
        box_texture_graph_evaluate(t, tex);
    }

    if (!tex || !tex->graph || !tex->handle || !tex->graph_sent) {
        goto done;
    }

    for (i = 0; node && i < tex->graph->node_count && index < 0; i ++) {
        if (tex->graph->nodes[i].entity == node) {
            index = i;
        }
    }

    if (node && index < 0) {
        goto done;
    }

    result = box_render_gpu_texture_graph_read(world, tex->handle, index, ticket);
done:
    return result;
}

/** Take the texture graph readbacks the GPU backend delivered and route them by the class of
 * their ticket: to the copies, to the previews, or to the readbacks that
 * box_render_texture_graph_reads returns.
 *
 * @param world The world
 * @param stage The stage the previews write with
 * @return Whether the world renders with the GPU backend
 */
static bool box_render_texture_reads_drain(
    ecs_world_t *world,
    ecs_world_t *stage)
{
    box_textures_t *t = box_textures_get(world);
    ecs_vec_t *queue = box_state(world, RenderTextureReads);
    ecs_vec_t reads;
    int32_t i;
    bool result;
    ecs_vec_init_t(NULL, &reads, box_render_texture_read_t, 0);
    result = box_render_gpu_texture_graph_reads(world, &reads);
    for (i = 0; i < ecs_vec_count(&reads); i ++) {
        box_render_texture_read_t *r = ecs_vec_get_t(&reads, box_render_texture_read_t, i);
        const box_texture_t *tex = t ? box_render_texture_graph_of(t, r->handle) : NULL;
        r->texture = tex ? tex->entity : 0;
        r->node = tex && r->index >= 0 && r->index < tex->graph->node_count
            ? tex->graph->nodes[r->index].entity : 0;
        if ((r->ticket & BOX_RENDER_READBACK_TICKET_MASK) == BOX_RENDER_CACHE_TICKET) {
            box_texture_cache_store(world, t, r->texture, r->ticket, &r->texels, r->width,
                r->height, r->format);
        } else if ((r->ticket & BOX_RENDER_READBACK_TICKET_MASK) == BOX_RENDER_READBACK_TICKET) {
            box_render_texture_readback_deliver(world, r);
        } else if (r->ticket & BOX_RENDER_PREVIEW_TICKET) {
            box_render_texture_preview_deliver(world, stage, r);
        } else if (queue) {
            *ecs_vec_append_t(NULL, queue, box_render_texture_read_t) = *r;
            continue;
        }

        ecs_os_free(r->texels);
    }

    ecs_vec_fini_t(NULL, &reads, box_render_texture_read_t);

    return result;
}

bool box_render_texture_graph_reads(
    ecs_world_t *world,
    ecs_vec_t *out)
{
    ecs_vec_t *queue = box_state(world, RenderTextureReads);
    bool result = box_render_texture_reads_drain(world, world);
    int32_t i;
    for (i = 0; queue && i < ecs_vec_count(queue); i ++) {
        *ecs_vec_append_t(NULL, out, box_render_texture_read_t) =
            *ecs_vec_get_t(queue, box_render_texture_read_t, i);
    }

    if (queue) {
        ecs_vec_clear(queue);
    }

    return result;
}

/** Route the texture graph readbacks the GPU backend delivered since the last frame.
 *
 * @param it The iterator of the system
 */
static void BoxRenderTextureReads(
    ecs_iter_t *it)
{
    box_render_texture_reads_drain(it->world, it->stage);
}

/** Queue every graph and node kind for a restarted backend.
 *
 * @param t The registry
 */
static void box_render_texture_graphs_requeue(
    box_textures_t *t)
{
    int32_t id, count = box_graph_kinds_count(&t->node_kinds);
    for (id = 1; id <= count; id ++) {
        box_texture_node_kind(t, id)->sent = false;
    }

    ecs_vec_clear(&t->graph_released);
    ecs_iter_t it = ecs_query_iter(t->world, t->entries);
    while (ecs_query_next(&it)) {
        const TextureEntry *entries = ecs_field(&it, TextureEntry, 0);
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            box_texture_t *tex = entries[i].texture;
            if (tex->graph_cached && !tex->pixels) {
                tex->graph_cached = false;
            }

            if (tex->graph && !tex->graph_cached && !tex->graph_queued) {
                tex->graph_queued = true;
                *ecs_vec_append_t(NULL, &t->graph_queued, ecs_entity_t) = tex->entity;
            }

            tex->graph_sent = false;
            tex->graph_awaited = false;
            tex->graph_outcome = 0;
        }
    }

    t->graph_awaited = 0;
}

/** Send the image of a texture.
 *
 * @param p The packet
 * @param t The registry
 * @param tex The texture
 * @return Bytes of the image
 */
static uint32_t box_render_texture_send(
    box_render_packet_t *p,
    box_textures_t *t,
    box_texture_t *tex)
{
    uint32_t size = box_render_texture_size(tex);
    box_render_texture_handle_of(t, tex);
    box_render_texture_desc_t *desc = box_render_packet_resource(p, BOX_RENDER_TEXTURE,
        BOX_RENDER_CREATE, tex->handle, (uint32_t)sizeof(box_render_texture_desc_t) + size);
    desc->width = (uint32_t)tex->width;
    desc->height = (uint32_t)tex->height;
    desc->single_channel = tex->single_channel;
    desc->graph = tex->graph_cached && tex->graph;
    desc->base_only = tex->base_only;
    desc->format = desc->graph ? (uint32_t)tex->graph->format : 0u;
    ecs_os_memcpy(desc + 1, tex->pixels, (ecs_size_t)size);
    t->bind_serial += !tex->sent;
    tex->sent = true;
    tex->revision ++;
    box_texture_readback_touch(t, tex->entity);
    if (desc->graph && !box_texture_readback_get(t, tex->entity)) {
        ecs_os_free(tex->pixels);
        tex->pixels = NULL;
    }

    return size;
}

/** Send the queued images, at most a budget of bytes per packet unless it is the first one
 * or every image goes to a restarted backend.
 *
 * @param p The packet
 * @param t The registry
 * @param all Whether to send every queued image
 */
static void box_render_textures_send(
    box_render_packet_t *p,
    box_textures_t *t,
    bool all)
{
    int32_t i, kept = 0, count = ecs_vec_count(&t->queued);
    ecs_entity_t *queued = ecs_vec_first(&t->queued);
    uint64_t bytes = 0;
    for (i = 0; i < count; i ++) {
        box_texture_t *tex = box_texture_entry(t, queued[i]);
        if (!tex || !tex->pixels) {
            if (tex) {
                tex->queued = false;
            }

            continue;
        }

        if (!all && bytes && bytes + box_render_texture_size(tex) > BOX_RENDER_TEXTURE_BUDGET)
        {
            queued[kept ++] = queued[i];
            continue;
        }

        bytes += box_render_texture_send(p, t, tex);
        tex->queued = false;
    }

    ecs_vec_set_count_t(NULL, &t->queued, ecs_entity_t, kept);
}

/** Queue every image the previous backend had, from the copy the registry keeps, so the
 * first packet to a restarted backend has all of them.
 *
 * @param t The registry
 */
static void box_render_textures_requeue(
    box_textures_t *t)
{
    ecs_iter_t it = ecs_query_iter(t->world, t->entries);
    while (ecs_query_next(&it)) {
        const TextureEntry *entries = ecs_field(&it, TextureEntry, 0);
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            box_texture_t *tex = entries[i].texture;
            if (tex->sent && tex->pixels && !tex->queued) {
                tex->queued = true;
                *ecs_vec_append_t(NULL, &t->queued, ecs_entity_t) = tex->entity;
            }

            t->bind_serial += tex->sent;
            tex->sent = false;
        }
    }
}

/** Release removed textures, send loaded images and set the sampler anisotropy.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractTextures(
    ecs_iter_t *it)
{
    box_render_textures_t *state = it->ctx;
    ecs_world_t *world = it->world;
    box_textures_t *t = box_textures_get(world);
    box_render_packet_t *p = box_render_packet(world);
    bool restart = false;
    int32_t i;
    p->anisotropy = BOX_RENDER_ANISOTROPY_DEFAULT;
    if (!t) {
        goto done;
    }

    if (p->generation != state->generation) {
        if (state->generation) {
            for (i = 0; i < ecs_vec_count(&t->released); i ++) {
                *ecs_vec_append_t(NULL, &t->free_handles, uint32_t) =
                    *ecs_vec_get_t(&t->released, uint32_t, i);
            }

            ecs_vec_clear(&t->released);
            box_render_textures_requeue(t);
            box_render_texture_graphs_requeue(t);
            restart = true;
        }

        state->generation = p->generation;
    }

    box_render_texture_graph_outcomes(it->stage, t);
    box_render_texture_graphs_release(p, t);
    for (i = 0; i < ecs_vec_count(&t->released); i ++) {
        uint32_t handle = *ecs_vec_get_t(&t->released, uint32_t, i);
        box_render_packet_resource(p, BOX_RENDER_TEXTURE, BOX_RENDER_DESTROY, handle, 0);
        *ecs_vec_append_t(NULL, &t->free_handles, uint32_t) = handle;
    }

    ecs_vec_clear(&t->released);
    box_render_textures_send(p, t, restart);
    box_render_texture_graphs_send(world, state, p, t);
    const TextureGraphCache *cache = ecs_singleton_get(world, TextureGraphCache);
    p->texture_graph_budget = cache ? cache->budget : 0;
    p->anisotropy = box_textures_anisotropy(world, t);
done:
    return;
}

void box_render_textures_init(
    ecs_world_t *world)
{
    box_render_textures_t *state = ecs_os_calloc_t(box_render_textures_t);
    ecs_map_t *targets = ecs_os_calloc_t(ecs_map_t);
    ecs_set_name_prefix(world, "Render");
    ECS_COMPONENT_DEFINE(world, RenderTargetTextures);
    ecs_set_name_prefix(world, NULL);
    ecs_set_hooks(world, RenderTargetTextures, {
        .ctor = flecs_default_ctor,
        .dtor = box_render_target_textures_dtor,
        .move = box_render_target_textures_move
    });
    ecs_map_init(targets, NULL);
    ecs_singleton_set(world, RenderTargetTextures, { .targets = targets, .epoch = 1 });
    ecs_vec_t *reads = ecs_os_calloc_t(ecs_vec_t);
    ecs_set_name_prefix(world, "Render");
    ECS_COMPONENT_DEFINE(world, RenderTextureReads);
    ecs_set_name_prefix(world, NULL);
    box_state_hooks(world, RenderTextureReads, box_render_texture_reads_free);
    ecs_vec_init_t(NULL, reads, box_render_texture_read_t, 0);
    ecs_singleton_set(world, RenderTextureReads, { .reads = reads });
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.Textures" }),
        .phase = RenderExtract,
        .run = BoxRenderExtractTextures,
        .ctx = state,
        .ctx_free = ecs_os_api.free_
    });
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.TextureReads" }),
        .phase = RenderExtract,
        .run = BoxRenderTextureReads
    });
}
