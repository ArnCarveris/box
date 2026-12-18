/**
 * @file texture/graph.c
 * @brief Node kinds of texture graphs and the build of a TextureGraph into a compiled graph.
 *
 * A change of a TextureGraph or of a node it reached marks it; the build at the end of the frame
 * walks it from its output, checks it and compiles it into the registry entry of the texture,
 * which the render extract sends to the backend. The backend evaluates it into the image.
 */

#include "texture.h"
#include "../render/render.h"
#include "../graph/hash.h"
#include <math.h>

/** Most nodes of a graph */
#define BOX_TEXTURE_GRAPH_NODES (1024)

/** Most texels the window of a graph on DomainWorld is grown by on each side */
#define BOX_TEXTURE_GRAPH_APRON (1024)

/** State of the build of one graph */
struct box_texture_graph_build_t {
    box_graph_walk_t walk;      /**< The walk from the output, with the index of a node or -1 as
                                 *   result, of the texture entity with the TextureGraph */
    ecs_world_t *world;         /**< The world or a stage */
    box_textures_t *t;          /**< The registry */
    ecs_vec_t nodes;            /**< box_texture_graph_node_t in topological order */
    ecs_vec_t params;           /**< uint8_t, parameter bytes of the nodes */
    ecs_vec_t textures;         /**< box_texture_graph_texture_t, the textures the nodes sample
                                 *   in node order */
    TextureGraphDomain domain;  /**< Coordinates of the texels of the graph */
    double origin[2];           /**< World x and z of the first texel on DomainWorld */
    float spacing[2];           /**< Meters between neighbouring texels on DomainWorld */
    ecs_vec_t window;           /**< uint8_t, window elements of the nodes on DomainWorld, which
                                 *   follow the parameter bytes of every node */
    bool prepare;
    ecs_vec_t elements;
    ecs_vec_t areas;            /**< int32_t, nodes on DomainWorld whose array parameter is packed
                                 *   for the area of the graph once its apron is known */
};

/** Graphs between a graph and the CPU copies that depend on its image that are searched */
#define BOX_TEXTURE_GRAPH_COPY_DEPTH (8)

/** Result of a node that was not compiled */
static const int32_t box_texture_graph_incomplete = -1;

box_texture_node_kind_t* box_texture_node_kind(
    const box_textures_t *t,
    int32_t id)
{
    return t ? box_graph_kind(&t->node_kinds, id) : NULL;
}

const char* box_texture_node_kind_source(
    ecs_world_t *world,
    const box_textures_t *t,
    box_texture_node_kind_t *kind)
{
    box_file_stamp_t stamp = {0};
    char *found = NULL;
    if (kind->source) {
        goto done;
    }

    found = box_file_locate(kind->file);
    if (found) {
        box_file_stamp(found, &stamp);
        kind->source = box_file_read(found, 0, NULL);
    }

    if (kind->source) {
        box_file_watch_add(world, t->watch, kind->component, found, &stamp);
    } else {
        char *name = ecs_get_path(world, kind->component);
        ecs_err("texture node kind '%s': cannot read '%s'", name, kind->file);
        ecs_os_free(name);
        kind->source = ecs_os_strdup("");
    }

done:
    ecs_os_free(found);

    return kind->source;
}

void box_texture_node_kind_reload(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t component)
{
    box_texture_node_kind_t *kind = box_graph_kind_of(&t->node_kinds, component);
    if (kind && kind->file) {
        box_file_watch_clear(world, t->watch, component);
        ecs_os_free(kind->source);
        kind->source = NULL;
        kind->sent = false;
        box_texture_graphs_touch(t, 0);
    }
}

/** Free the strings a node kind owns.
 *
 * @param ptr The kind, a box_texture_node_kind_t
 */
static void box_texture_node_kind_strings_free(
    void *ptr)
{
    box_texture_node_kind_t *kind = ptr;
    int32_t i;
    for (i = 0; i < kind->input_count; i ++) {
        ecs_os_free(ECS_CONST_CAST(char*, kind->inputs[i].name));
        ecs_os_free(ECS_CONST_CAST(char*, kind->inputs[i].value));
    }

    for (i = 0; i < kind->param_count; i ++) {
        ecs_os_free(ECS_CONST_CAST(char*, kind->params[i].name));
    }

    ecs_os_free(ECS_CONST_CAST(char*, kind->array.name));

    ecs_os_free(kind->function);
    ecs_os_free(kind->source);
    ecs_os_free(kind->file);
    ecs_os_free(kind->texture);
    ecs_os_free(kind->linear);
}

void box_texture_graph_free(
    box_texture_graph_t *graph)
{
    if (graph) {
        ecs_os_free(graph->nodes);
        ecs_os_free(graph->params);
        ecs_os_free(graph->textures);
        ecs_os_free(graph);
    }
}


void box_texture_graph_clear(
    box_textures_t *t,
    box_texture_t *tex)
{
    box_graph_reach_drop(&t->reach, tex->entity, &tex->reached);
    box_texture_graph_free(tex->graph);
    tex->graph = NULL;
    ecs_vec_fini_t(NULL, &tex->reached, ecs_entity_t);
    tex->graph_dirty = false;
    tex->graph_waiting = false;
    tex->graph_sent = false;
    tex->graph_pending = false;
    tex->graph_outcome = 0;
    tex->graph_cached = false;
    box_texture_cache_free(tex->cache);
    tex->cache = NULL;
    if (tex->graph_awaited) {
        tex->graph_awaited = false;
        t->graph_awaited --;
    }
}

void box_texture_graphs_fini(
    box_textures_t *t)
{
    box_graph_kinds_fini(&t->node_kinds);
    for (int32_t i = 0; i < ecs_vec_count(&t->graph_programs); i ++) {
        box_texture_graph_free(*ecs_vec_get_t(&t->graph_programs, box_texture_graph_t*, i));
    }

    ecs_vec_fini_t(NULL, &t->graph_programs, box_texture_graph_t*);
    ecs_vec_fini_t(NULL, &t->graph_queued, ecs_entity_t);
    ecs_vec_fini_t(NULL, &t->graph_released, uint32_t);
    ecs_vec_fini_t(NULL, &t->reload, ecs_entity_t);
    ecs_vec_fini_t(NULL, &t->graph_build, ecs_entity_t);
    ecs_vec_fini_t(NULL, &t->graph_sampling, ecs_entity_t);
    box_graph_reach_fini(&t->reach);
}

void box_texture_graph_list(
    box_textures_t *t,
    box_texture_t *tex)
{
    box_graph_list(&t->graph_build, &tex->graph_listed, tex->entity);
}

void box_texture_graph_request(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t e)
{
    box_texture_t *tex = box_texture_entry(t, e);
    box_texture_cancel(world, t, e);
    if (tex) {
        tex->graph_dirty = true;
        box_texture_graph_list(t, tex);
    }

    box_texture_status(world, e, LoadPending, box_texture_revision(world, e), NULL);
}

void box_texture_graphs_touch(
    box_textures_t *t,
    ecs_entity_t e)
{
    int32_t i;
    if (!e) {
        ecs_iter_t it = ecs_query_iter(t->world, t->entries);
        while (ecs_query_next(&it)) {
            const TextureEntry *entries = ecs_field(&it, TextureEntry, 0);
            int32_t j;
            for (j = 0; j < it.count; j ++) {
                box_texture_t *tex = entries[j].texture;
                if (ecs_vec_count(&tex->reached)) {
                    tex->graph_dirty = true;
                    box_texture_graph_list(t, tex);
                }
            }
        }

        goto done;
    }

    int32_t count;
    const ecs_entity_t *g = box_graph_reach_graphs(&t->reach, e, &count);
    for (i = 0; i < count; i ++) {
        box_texture_t *tex = box_texture_entry(t, g[i]);
        const box_texture_graph_t *graph = tex ? tex->graph : NULL;
        if (e == t->changed_node && graph && graph->domain == DomainWorld &&
            graph->spacing[0] > 0 && graph->spacing[1] > 0)
        {
            double sx = graph->spacing[0], sz = graph->spacing[1];
            double x = graph->origin[0], z = graph->origin[1];
            int32_t apron = graph->apron + 1;
            bool hit = false;
            for (int32_t j = 0; j < t->changed_count && !hit; j ++) {
                const double *b = t->changed_rects + j * 4;
                hit = b[0] <= x + (graph->width - 1 + apron) * sx &&
                    b[1] <= z + (graph->height - 1 + apron) * sz &&
                    b[2] >= x - apron * sx && b[3] >= z - apron * sz;
            }

            if (!hit) {
                continue;
            }
        }

        if (tex) {
            tex->graph_dirty = true;
            if (!tex->defer_refresh || !graph || !tex->defer_refresh(t->world, g[i])) {
                box_texture_graph_list(t, tex);
            }
        }
    }

done:
    return;
}

/** Build again the graphs that reached a node whose node component was set or removed, also
 * when the node is deleted.
 *
 * @param it The iterator of the observer
 */
static void BoxTextureNodeChanged(
    ecs_iter_t *it)
{
    box_textures_t *t = box_textures_get(it->world);
    int32_t i;
    if (!t || ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        box_texture_graphs_touch(t, it->entities[i]);
    }

done:
    return;
}

/** Build again the graphs that sample the texture of a surface whose status was written, so a
 * graph held while the surface had no size builds once it has one.
 *
 * @param it The iterator of the observer
 */
static void BoxTextureSurfaceStatus(
    ecs_iter_t *it)
{
    box_textures_t *t = box_textures_get(it->world);
    int32_t i;
    if (!t || ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        const Surface *s = ecs_get(it->world, it->entities[i], Surface);
        if (s && s->texture) {
            box_texture_graphs_touch(t, s->texture);
        }
    }

done:
    return;
}

/** Copy the description of a node kind into a kind of the registry, checking it.
 *
 * @param kind The kind, its strings receive copies
 * @param desc The description
 * @return 0 on success, -1 when the description is invalid
 */
static int box_texture_node_kind_fill(
    box_texture_node_kind_t *kind,
    const box_texture_node_desc_t *desc)
{
    int32_t i, offset = 0, result = 0;
    bool any = false;
    kind->component = desc->component;
    kind->output = desc->output;
    kind->output_type = desc->output_type;
    kind->flags = desc->flags;
    kind->passes = desc->passes > 1 ? desc->passes : 1;
    if (kind->passes > 1) {
        kind->flags |= BOX_TEXTURE_NODE_NEIGHBOURHOOD;
    }

    if (kind->passes > BOX_TEXTURE_NODE_PASSES) {
        result = -1;
    }

    kind->function = ecs_os_strdup(desc->function);
    kind->source = ecs_os_strdup(desc->source);
    kind->file = desc->source ? NULL : ecs_os_strdup(desc->file);
    kind->flags &= ~(BOX_TEXTURE_NODE_SAMPLES | BOX_TEXTURE_NODE_WINDOW);
    kind->window = desc->window;
    kind->window_size = desc->window ? desc->window_size : 0;
    kind->reach = desc->reach;
    if (desc->window) {
        kind->flags |= BOX_TEXTURE_NODE_WINDOW;
        if (desc->window_size < 1 || desc->window_size > BOX_TEXTURE_NODE_WINDOW_MAX) {
            result = -1;
        }
    }

    if (desc->texture) {
        kind->flags |= BOX_TEXTURE_NODE_SAMPLES;
        kind->texture = ecs_os_strdup(desc->texture);
        kind->texture_offset = desc->texture_offset;
        kind->linear = desc->linear ? ecs_os_strdup(desc->linear) : NULL;
        kind->linear_offset = desc->linear_offset;
    }

    for (i = 0; i < BOX_TEXTURE_NODE_INPUTS && desc->inputs[i].name; i ++) {
        kind->inputs[i] = desc->inputs[i];
        kind->inputs[i].name = ecs_os_strdup(desc->inputs[i].name);
        kind->inputs[i].value = desc->inputs[i].value
            ? ecs_os_strdup(desc->inputs[i].value)
            : NULL;
        kind->input_count ++;
        any = any || desc->inputs[i].type == TexAny;
    }

    for (i = 0; i < BOX_TEXTURE_NODE_PARAMS && desc->params[i].name; i ++) {
        bool flag = desc->params[i].kind == BOX_TEXTURE_PARAM_BOOL;
        ecs_size_t size = flag ? ECS_SIZEOF(uint32_t) : desc->params[i].size;
        int32_t align = size <= 4 ? 4 : size <= 8 ? 8 : 16;
        kind->params[i] = desc->params[i];
        kind->params[i].name = ecs_os_strdup(desc->params[i].name);
        kind->param_count ++;
        if (flag ? desc->params[i].size != ECS_SIZEOF(bool)
            : (size < 4 || size > 16 || size % 4))
        {
            result = -1;
        }

        offset = (offset + align - 1) / align * align;
        kind->param_offsets[i] = offset;
        offset += size;
    }

    kind->types_offset = -1;
    if (any) {
        kind->types_offset = (offset + 3) / 4 * 4;
        offset = kind->types_offset + ECS_SIZEOF(uint32_t);
    }

    kind->param_size = (offset + 15) / 16 * 16;
    kind->array_header = -1;
    if (desc->array.name) {
        kind->array = desc->array;
        kind->array.name = ecs_os_strdup(desc->array.name);
        kind->array.stride = desc->array.stride > 1 ? desc->array.stride : 1;
        kind->array_header = kind->param_size;
        kind->param_size += 16;
        if (desc->array.max < 1 ||
            desc->array.max * kind->array.stride > BOX_TEXTURE_NODE_ARRAY_MAX ||
            (!desc->array.pack && (desc->array.size < 4 ||
                desc->array.size > 16 * kind->array.stride)))
        {
            result = -1;
        }
    }

    kind->node_size = kind->param_size + kind->input_count * 16;
    if (kind->param_size > BOX_TEXTURE_NODE_PARAM_BYTES) {
        result = -1;
    }

    return result;
}

/** Describe a node kind in the reflected TextureNodeKind of its component.
 *
 * @param world The world
 * @param kind The kind
 */
static void box_texture_node_kind_reflect(
    ecs_world_t *world,
    const box_texture_node_kind_t *kind)
{
    TextureNodeKind value = {
        .id = kind->id,
        .output = kind->output,
        .input_count = kind->input_count,
        .param_count = kind->param_count,
        .param_size = kind->param_size,
        .array = kind->array.name,
        .array_max = kind->array.name ? kind->array.max : 0,
        .array_header = kind->array_header,
        .types_offset = kind->types_offset,
        .function = kind->function,
        .neighbourhood = (kind->flags & BOX_TEXTURE_NODE_NEIGHBOURHOOD) != 0,
        .animated = (kind->flags & BOX_TEXTURE_NODE_ANIMATED) != 0,
        .plane = (kind->flags & BOX_TEXTURE_NODE_PLANE) != 0,
        .passes = kind->passes,
        .texture = kind->texture
    };
    int32_t i;
    for (i = 0; i < kind->input_count; i ++) {
        value.inputs[i].name = kind->inputs[i].name;
        value.inputs[i].type = kind->inputs[i].type;
        value.inputs[i].fallback = kind->inputs[i].value != NULL;
        value.inputs[i].value = kind->inputs[i].value;
        value.inputs[i].coords = kind->inputs[i].coords;
    }

    for (i = 0; i < kind->param_count; i ++) {
        value.params[i].name = kind->params[i].name;
        value.params[i].offset = kind->param_offsets[i];
        value.params[i].size = kind->params[i].kind == BOX_TEXTURE_PARAM_BOOL
            ? ECS_SIZEOF(uint32_t)
            : kind->params[i].size;
    }

    ecs_set_ptr(world, kind->component, TextureNodeKind, &value);
}

void box_texture_window_lattice(
    const double origin[2],
    float frequency,
    float lacunarity,
    int32_t octaves,
    uint32_t *out)
{
    float f = frequency;
    int32_t o, k;
    for (o = 0; o < octaves; o ++) {
        for (k = 0; k < 2; k ++) {
            double at = origin[k] * (double)f;
            double cell = floor(at);
            float frac = (float)(at - cell);
            if (!(frac < 1.0f)) {
                frac = 0;
                cell += 1;
            }

            if (!isfinite(cell) || f <= 0) {
                cell = 0;
                frac = 0;
            }

            out[o * 4 + k] = (uint32_t)(int64_t)fmod(cell, 4294967296.0);
            ecs_os_memcpy(&out[o * 4 + 2 + k], &frac, ECS_SIZEOF(float));
        }

        f *= lacunarity;
    }
}

int32_t box_texture_node_register(
    ecs_world_t *world,
    const box_texture_node_desc_t *desc)
{
    return box_texture_node_register_cpu(world, desc, NULL);
}

int32_t box_texture_node_register_cpu(
    ecs_world_t *world,
    const box_texture_node_desc_t *desc,
    box_texture_node_cpu_t cpu)
{
    box_textures_t *t = box_textures_get(world);
    box_texture_node_kind_t *kind = NULL;
    int32_t result = 0;
    bool gpu = desc && desc->function && (desc->source || desc->file);
    if (!t || !desc || !desc->component || (!gpu && (!cpu || desc->function))) {
        ecs_err("box_texture_node_register: invalid node kind description");
        goto done;
    }

    kind = ecs_os_calloc_t(box_texture_node_kind_t);
    if (box_texture_node_kind_fill(kind, desc)) {
        char *name = ecs_get_path(world, desc->component);
        ecs_err("box_texture_node_register: node kind '%s' has a parameter of an invalid size, "
            "more than %d parameter bytes, more than %d passes, an invalid array or an invalid "
            "window size", name, BOX_TEXTURE_NODE_PARAM_BYTES, BOX_TEXTURE_NODE_PASSES);
        ecs_os_free(name);
        box_texture_node_kind_strings_free(kind);
        ecs_os_free(kind);
        goto done;
    }

    kind = box_graph_kind_put(world, &t->node_kinds, desc->component, kind,
        ECS_SIZEOF(box_texture_node_kind_t), BoxTextureNodeChanged, &result);
    kind->id = result;
    kind->cpu = cpu;
    kind->sent = false;
    if (kind->function) {
        box_texture_node_kind_reflect(world, kind);
    }

    box_texture_graphs_touch(t, 0);
done:
    return result;
}

/** Write the array parameter of a node: its header and its elements after the constants of
 * its inputs, failing the build with more elements than the kind takes or invalid ones.
 *
 * @param b The build
 * @param e The node entity
 * @param kind Its kind, with an array parameter
 * @param ptr Its node component
 * @param params Its parameter bytes, zeroed
 * @param origin The origin of the window on DomainWorld for the pack of the kind, NULL for none
 * @param area The area the graph evaluates with origin, NULL for none
 */
static void box_texture_graph_array(
    box_texture_graph_build_t *b,
    ecs_entity_t e,
    const box_texture_node_kind_t *kind,
    const uint8_t *ptr,
    uint8_t *params,
    const double *origin,
    const double *area)
{
    const ecs_vec_t *vec = (const ecs_vec_t*)(ptr + kind->array.offset);
    int32_t i, count = ecs_vec_count(vec);
    int32_t first = ecs_vec_count(&b->elements);
    int32_t stride = kind->array.stride * 16;
    uint32_t *header = (uint32_t*)(params + kind->array_header);
    char *problem = NULL;
    if (count > kind->array.max && !(kind->array.area && area)) {
        box_graph_walk_node_error(&b->walk, e, "has %d elements in %s, more than %d", count,
            kind->array.name, kind->array.max);
        goto done;
    }

    header[0] = (uint32_t)first / 16u;
    int32_t capacity = kind->array.pack ? kind->array.max : count;
    if (!capacity) {
        goto done;
    }

    uint8_t *elements = ecs_vec_grow_t(NULL, &b->elements, uint8_t, capacity * stride);
    if (kind->array.pack) {
        ecs_os_memset(elements, 0, capacity * stride);
        problem = kind->array.pack(ptr, origin, area, capacity, (uint32_t*)elements, &count);
        if (!problem) {
            ecs_assert(count >= 0 && count <= capacity, ECS_INVALID_PARAMETER, NULL);
            ecs_vec_set_count_t(NULL, &b->elements, uint8_t, first + count * stride);
        }
    } else if (kind->array.size == stride) {
        ecs_os_memcpy(elements, ecs_vec_first(vec), count * stride);
    } else {
        const uint8_t *data = ecs_vec_first(vec);
        ecs_os_memset(elements, 0, count * stride);
        for (i = 0; i < count; i ++) {
            ecs_os_memcpy(elements + i * stride, data + i * kind->array.size, kind->array.size);
        }
    }

    header[1] = (uint32_t)count;
    if (problem) {
        char *name = box_graph_entity_name(b->world, e);
        box_graph_walk_error(&b->walk, "node '%s': %s", name, problem);
        ecs_os_free(name);
        ecs_os_free(problem);
    }

done:
    return;
}

TextureValueType box_texture_graph_follow(
    const TextureValueType *inputs,
    uint32_t used)
{
    TextureValueType result = TexVector;
    bool scalar = false, vector = false;
    int32_t i;
    for (i = 0; i < BOX_TEXTURE_NODE_INPUTS; i ++) {
        if (used & (1u << i)) {
            scalar = scalar || inputs[i] == TexScalar;
            vector = vector || inputs[i] == TexVector;
        }
    }

    if (scalar && !vector) {
        result = TexScalar;
    }

    return result;
}

/** Get the type of the value of a node.
 *
 * @param kind Its kind
 * @param ptr Its component
 * @param inputs Type of the node of each input, TexAny for none
 * @return The type, TexScalar or TexVector
 */
static TextureValueType box_texture_graph_output_type(
    const box_texture_node_kind_t *kind,
    const void *ptr,
    const TextureValueType *inputs)
{
    TextureValueType result = kind->output;
    if (result == TexAny && kind->output_type) {
        result = kind->output_type(ptr, inputs);
    }

    if (result == TexAny) {
        result = box_texture_graph_follow(inputs, (1u << kind->input_count) - 1);
    }

    return result;
}

/** Append the compiled node of an entity whose inputs are compiled, with its parameters and
 * the constants of its inputs without a node.
 *
 * @param b The build
 * @param e The node entity
 * @param kind Its kind
 * @param ptr Its node component
 * @param inputs Index of the node of each input, -1 for none
 * @param texture Index of the texture it samples, -1 for none
 * @return Index of the node
 */
static int32_t box_texture_graph_append(
    box_texture_graph_build_t *b,
    ecs_entity_t e,
    const box_texture_node_kind_t *kind,
    const uint8_t *ptr,
    const int32_t *inputs,
    int32_t texture)
{
    int32_t i, offset = ecs_vec_count(&b->params);
    int32_t result = ecs_vec_count(&b->nodes);
    TextureValueType types[BOX_TEXTURE_NODE_INPUTS] = { TexAny, TexAny, TexAny, TexAny };
    uint32_t word = 0;
    for (i = 0; i < kind->input_count; i ++) {
        if (inputs[i] >= 0) {
            types[i] = ecs_vec_get_t(&b->nodes, box_texture_graph_node_t, inputs[i])->output;
            word |= types[i] == TexScalar ? (1u << i) : (1u << (4 + i));
        }
    }

    uint8_t *params = ecs_vec_grow_t(NULL, &b->params, uint8_t, kind->node_size);
    ecs_os_memset(params, 0, kind->node_size);
    for (i = 0; i < kind->param_count; i ++) {
        if (kind->params[i].kind == BOX_TEXTURE_PARAM_BOOL) {
            uint32_t flag = *(const bool*)(ptr + kind->params[i].offset) ? 1u : 0u;
            ecs_os_memcpy(params + kind->param_offsets[i], &flag, ECS_SIZEOF(uint32_t));
        } else {
            ecs_os_memcpy(params + kind->param_offsets[i], ptr + kind->params[i].offset,
                kind->params[i].size);
        }
    }

    for (i = 0; i < kind->input_count; i ++) {
        const box_texture_node_input_t *in = &kind->inputs[i];
        if (inputs[i] < 0 && in->value) {
            ecs_os_memcpy(params + kind->param_size + i * 16, ptr + in->value_offset,
                in->type == TexScalar ? ECS_SIZEOF(float) : 4 * ECS_SIZEOF(float));
        }
    }

    if (kind->types_offset >= 0) {
        ecs_os_memcpy(params + kind->types_offset, &word, ECS_SIZEOF(uint32_t));
    }

    if (kind->array.name && kind->array.area && b->domain == DomainWorld && e) {
        ecs_vec_append_t(NULL, &b->areas, int32_t)[0] = result;
    } else if (kind->array.name) {
        box_texture_graph_array(b, e, kind, ptr, params, NULL, NULL);
    }

    int32_t window = -1, reach = 0;
    if (b->domain == DomainWorld && kind->window) {
        window = ecs_vec_count(&b->window);
        uint8_t *elements = ecs_vec_grow_t(NULL, &b->window, uint8_t, kind->window_size * 16);
        ecs_os_memset(elements, 0, kind->window_size * 16);
        kind->window(ptr, b->origin, (uint32_t*)elements);
    }

    if (b->domain == DomainWorld && (kind->flags & BOX_TEXTURE_NODE_NEIGHBOURHOOD)) {
        float texel = glm_min(b->spacing[0], b->spacing[1]);
        float texels = kind->reach ? kind->reach(ptr, texel) : (float)kind->passes;
        if (!(texels >= 0)) {
            char *component = ecs_get_path(b->world, kind->component);
            box_graph_walk_node_error(&b->walk, e, "(%s) does not work on DomainWorld", component);
            ecs_os_free(component);
        }

        reach = texels >= 0 ? (int32_t)ceilf(glm_min(texels, 65536.0f)) : 0;
    }

    box_texture_graph_node_t *node = ecs_vec_append_t(NULL, &b->nodes,
        box_texture_graph_node_t);
    ecs_os_memset_t(node, 0, box_texture_graph_node_t);
    node->entity = e;
    node->window = window;
    node->reach = reach;
    node->kind = kind->id;
    node->output = box_texture_graph_output_type(kind, ptr, types);
    node->params = offset;
    node->param_size = kind->node_size;
    node->texture = texture;
    for (i = 0; i < BOX_TEXTURE_NODE_INPUTS; i ++) {
        node->inputs[i] = i < kind->input_count ? inputs[i] : -1;
    }

    return result;
}

/** Check that a node outputs the type an input expects.
 *
 * @param b The build
 * @param e The node entity
 * @param output Type of the node
 * @param from Node of the input
 * @param input Name of the input
 * @param expected Type the input expects, TexAny for either
 */
static void box_texture_graph_check_type(
    box_texture_graph_build_t *b,
    ecs_entity_t e,
    TextureValueType output,
    ecs_entity_t from,
    const char *input,
    TextureValueType expected)
{
    if (expected != TexAny && output != expected) {
        char *name = box_graph_entity_name(b->world, e);
        char *from_name = box_graph_entity_name(b->world, from);
        box_graph_walk_error(&b->walk, "node '%s' outputs %s but input '%s' of node '%s' "
            "expects %s", name, output == TexScalar ? "Scalar" : "Vector", input, from_name,
            expected == TexScalar ? "Scalar" : "Vector");
        ecs_os_free(from_name);
        ecs_os_free(name);
    }
}

static bool box_texture_graph_node_samples_back(
    box_texture_graph_build_t *b,
    ecs_entity_t node,
    ecs_map_t *textures,
    ecs_map_t *nodes);

/** Check whether the TextureGraph of a texture samples the graph of a build, through the
 * textures its nodes sample and their graphs in turn.
 *
 * @param b The build
 * @param texture The texture entity
 * @param textures Texture entities visited
 * @param nodes Node entities visited
 * @return Whether it samples the graph
 */
static bool box_texture_graph_samples_back(
    box_texture_graph_build_t *b,
    ecs_entity_t texture,
    ecs_map_t *textures,
    ecs_map_t *nodes)
{
    const TextureGraph *graph = NULL;
    bool result = false;
    if (!ecs_is_alive(b->world, texture) || ecs_map_get(textures, texture)) {
        goto done;
    }

    ecs_map_insert(textures, texture, 1);
    graph = ecs_get(b->world, texture, TextureGraph);
    if (graph && graph->output) {
        result = box_texture_graph_node_samples_back(b, graph->output, textures, nodes);
    }

    if (graph && graph->substitute && graph->substitute_with && !result) {
        result = box_texture_graph_node_samples_back(b, graph->substitute_with, textures, nodes);
    }

done:
    return result;
}

/** Check whether a node or a node before it samples the graph of a build, directly or
 * through the graph of a texture it samples.
 *
 * @param b The build
 * @param node The node entity
 * @param textures Texture entities visited
 * @param nodes Node entities visited
 * @return Whether it samples the graph
 */
static bool box_texture_graph_node_samples_back(
    box_texture_graph_build_t *b,
    ecs_entity_t node,
    ecs_map_t *textures,
    ecs_map_t *nodes)
{
    const box_texture_node_kind_t *kind;
    const uint8_t *ptr = NULL;
    ecs_entity_t component;
    bool result = false;
    int32_t i, kinds;
    if (!ecs_is_alive(b->world, node) || ecs_map_get(nodes, node)) {
        goto done;
    }

    ecs_map_insert(nodes, node, 1);
    kind = box_graph_kind_find(b->world, &b->t->node_kinds, node, &component, &kinds);
    ptr = kind ? ecs_get_id(b->world, node, component) : NULL;
    if (!ptr) {
        goto done;
    }

    if (kind->texture) {
        ecs_entity_t texture = *(const ecs_entity_t*)(ptr + kind->texture_offset);
        result = texture == b->walk.graph ||
            (texture && box_texture_graph_samples_back(b, texture, textures, nodes));
    }

    for (i = 0; !result && i < kind->input_count; i ++) {
        ecs_entity_t in = *(const ecs_entity_t*)(ptr + kind->inputs[i].offset);
        result = in && box_texture_graph_node_samples_back(b, in, textures, nodes);
    }

done:
    return result;
}

/** Check whether an entity has an image to sample: a TexturePath, a TextureGen, a TextureGraph
 * or an image made by the engine.
 *
 * @param b The build
 * @param e The entity
 * @return Whether it is a texture
 */
static bool box_texture_graph_is_texture(
    box_texture_graph_build_t *b,
    ecs_entity_t e)
{
    return ecs_has(b->world, e, TexturePath) || ecs_has(b->world, e, TextureGen) ||
        ecs_has(b->world, e, TextureGraph) || ecs_has(b->world, e, TexturePixels);
}

/** Check the texture a node of a sampling kind samples and give it the next texture of the
 * graph: it fails the build when it is missing, part of a cycle of graphs or failed, waits a
 * frame for an entity without a texture component and holds the graph while it has no image.
 *
 * @param b The build
 * @param e The node entity
 * @param kind Its kind, BOX_TEXTURE_NODE_SAMPLES
 * @param ptr Its node component
 * @return Index of the texture, -1 when the build failed or waits
 */
static int32_t box_texture_graph_sample(
    box_texture_graph_build_t *b,
    ecs_entity_t e,
    const box_texture_node_kind_t *kind,
    const uint8_t *ptr)
{
    ecs_entity_t texture = *(const ecs_entity_t*)(ptr + kind->texture_offset);
    bool linear = kind->linear && *(const bool*)(ptr + kind->linear_offset);
    char *texture_name = NULL;
    const TextureStatus *status;
    int32_t result = -1, width, height, revision = 0;
    ecs_map_t textures, nodes;
    bool cycle;
    if (b->prepare) {
        goto bind;
    }

    if (!texture) {
        box_graph_walk_node_error(&b->walk, e, "samples no texture");
        goto done;
    }

    box_graph_walk_reach(&b->walk, texture);
    if (!ecs_is_alive(b->world, texture)) {
        box_graph_walk_node_error(&b->walk, e, "samples a missing texture #%u", (uint32_t)texture);
        goto done;
    }

    const TexturePath *path = ecs_get(b->world, texture, TexturePath);
    if (path && path->linear) {
        linear = false;
    }

    ecs_map_init(&textures, NULL);
    ecs_map_init(&nodes, NULL);
    cycle = texture == b->walk.graph ||
        box_texture_graph_samples_back(b, texture, &textures, &nodes);
    ecs_map_fini(&textures);
    ecs_map_fini(&nodes);
    if (cycle) {
        texture_name = ecs_get_path(b->world, texture);
        box_graph_walk_node_error(&b->walk, e, "samples texture '%s', which samples this graph: "
            "a cycle of graphs", texture_name);
        goto done;
    }

    if (box_surface_texture_size(b->world, texture, &width, &height)) {
        if (!width || !height) {
            box_graph_walk_hold(&b->walk);
        }

        goto bind;
    }

    if (!box_texture_graph_is_texture(b, texture)) {
        if (!box_graph_walk_wait(&b->walk)) {
            texture_name = ecs_get_path(b->world, texture);
            box_graph_walk_node_error(&b->walk, e, "samples '%s', which is not a texture",
                texture_name);
        }

        goto done;
    }

    status = ecs_get(b->world, texture, TextureStatus);
    if (status && status->state == LoadFailed) {
        texture_name = ecs_get_path(b->world, texture);
        box_graph_walk_node_error(&b->walk, e, "samples texture '%s', which failed: %s",
            texture_name, status->error ? status->error : "no image");
        goto done;
    }

    if (!status || (status->state != LoadReady && !status->revision)) {
        box_graph_walk_hold(&b->walk);
    }

    revision = status ? status->revision : 0;
bind:
    result = ecs_vec_count(&b->textures);
    *ecs_vec_append_t(NULL, &b->textures, box_texture_graph_texture_t) =
        (box_texture_graph_texture_t){ .entity = texture, .revision = revision,
            .linear = linear };
done:
    ecs_os_free(texture_name);

    return result;
}

/** Visit a node entity of a kind: visit its inputs, check their types and the texture it
 * samples, then compile it unless the walk waits or failed.
 *
 * @param walk The walk of the build
 * @param e The node entity
 * @param kind_ptr Its kind
 * @param component Its node component
 * @param result Receives the index of the node, -1 when it was not compiled
 */
static void box_texture_graph_node(
    box_graph_walk_t *walk,
    ecs_entity_t e,
    void *kind_ptr,
    const void *component,
    void *result)
{
    box_texture_graph_build_t *b = (box_texture_graph_build_t*)walk;
    const box_texture_node_kind_t *kind = kind_ptr;
    const uint8_t *ptr = component;
    int32_t inputs[BOX_TEXTURE_NODE_INPUTS] = { -1, -1, -1, -1 };
    int32_t i, texture = -1;
    if (!kind->function) {
        char *name = ecs_get_path(b->world, kind->component);
        box_graph_walk_node_error(walk, e, "(%s) is evaluated on the CPU only", name);
        ecs_os_free(name);
    } else if ((kind->flags & BOX_TEXTURE_NODE_PLANE) && b->domain != DomainPlane) {
        char *name = ecs_get_path(b->world, kind->component);
        box_graph_walk_node_error(walk, e, "(%s) works on DomainPlane only, the graph is on "
            "%s", name, b->domain == DomainWorld ? "DomainWorld" : "DomainSphere");
        ecs_os_free(name);
    }

    for (i = 0; i < kind->input_count && walk->state != BOX_GRAPH_WALK_ERROR; i ++) {
        ecs_entity_t in = *(const ecs_entity_t*)(ptr + kind->inputs[i].offset);
        if (!in) {
            continue;
        }

        box_graph_walk_visit(walk, in, e, kind->inputs[i].name, &inputs[i]);
        if (inputs[i] >= 0) {
            box_texture_graph_check_type(b, in,
                ecs_vec_get_t(&b->nodes, box_texture_graph_node_t, inputs[i])->output, e,
                kind->inputs[i].name, kind->inputs[i].type);
        }
    }

    if (walk->state != BOX_GRAPH_WALK_ERROR && (kind->flags & BOX_TEXTURE_NODE_SAMPLES)) {
        texture = box_texture_graph_sample(b, e, kind, ptr);
    }

    if (walk->state <= BOX_GRAPH_WALK_HOLD) {
        *(int32_t*)result = box_texture_graph_append(b, e, kind, ptr, inputs, texture);
    }
}

/** Resolve the longitude and latitude range of a graph on the sphere: an empty range is the
 * whole of it, a longitude range is at most a turn and the latitudes are clamped to the poles.
 *
 * @param graph The TextureGraph
 * @param out Receives the longitude start and end, the latitude start and end in radians
 */
static void box_texture_graph_region(
    const TextureGraph *graph,
    float out[4])
{
    const float turn = 2.0f * (float)GLM_PI;
    const float pole = 0.5f * (float)GLM_PI;
    float lon0 = graph->longitude_start, lon1 = graph->longitude_end;
    float lat0 = glm_clamp(graph->latitude_start, -pole, pole);
    float lat1 = glm_clamp(graph->latitude_end, -pole, pole);
    if (!isfinite(lon0) || !isfinite(lon1) || lon0 == lon1) {
        lon0 = 0;
        lon1 = turn;
    } else if (fabsf(lon1 - lon0) > turn) {
        lon1 = lon0 + (lon1 > lon0 ? turn : -turn);
    }

    if (!isfinite(lat0) || !isfinite(lat1) || lat0 == lat1) {
        lat0 = -pole;
        lat1 = pole;
    }

    out[0] = lon0;
    out[1] = lon1;
    out[2] = lat0;
    out[3] = lat1;
}

/** Resolve the window of a graph on DomainWorld: its origin and the meters between its texels.
 *
 * @param graph The TextureGraph
 * @param width Width of the image, capped
 * @param height Height of the image, capped
 * @param origin Receives the world x and z of the first texel
 * @param spacing Receives the meters between neighbouring texels along x and z
 */
static void box_texture_graph_window(
    const TextureGraph *graph,
    int32_t width,
    int32_t height,
    double origin[2],
    float spacing[2])
{
    const TextureGraphWindow *w = &graph->window;
    float sx = 1, sz;
    origin[0] = isfinite(w->x) ? w->x : 0;
    origin[1] = isfinite(w->z) ? w->z : 0;
    if (isfinite(w->width) && w->width > 0) {
        sx = w->width / (float)(width > 1 ? width - 1 : 1);
    }

    sz = sx;
    if (isfinite(w->depth) && w->depth > 0) {
        sz = w->depth / (float)(height > 1 ? height - 1 : 1);
    }

    spacing[0] = sx;
    spacing[1] = sz;
}

/** Get the texels the window of a graph on DomainWorld is grown by on each side: the largest sum
 * of the reaches of the neighbourhood nodes along a path from the output, so every node reads
 * its inputs where they were evaluated from the window itself.
 *
 * @param b The build, its nodes in topological order
 * @return The texels
 */
static int32_t box_texture_graph_apron(
    box_texture_graph_build_t *b)
{
    int32_t n = ecs_vec_count(&b->nodes), i, j, result = 0;
    const box_texture_graph_node_t *nodes = ecs_vec_first(&b->nodes);
    int32_t *sum = ecs_os_calloc_n(int32_t, n > 0 ? n : 1);
    for (i = 0; i < n; i ++) {
        int32_t deepest = 0;
        for (j = 0; j < BOX_TEXTURE_NODE_INPUTS; j ++) {
            int32_t in = nodes[i].inputs[j];
            if (in >= 0 && sum[in] > deepest) {
                deepest = sum[in];
            }
        }

        sum[i] = nodes[i].reach + deepest;
        if (sum[i] > BOX_TEXTURE_GRAPH_APRON) {
            sum[i] = BOX_TEXTURE_GRAPH_APRON;
        }
    }

    result = n > 0 ? sum[n - 1] : 0;
    ecs_os_free(sum);

    return result;
}

/** Pack the array parameters of the nodes on DomainWorld that depend on the area the graph
 * evaluates: its window grown by its apron.
 *
 * @param b The build, its nodes in topological order
 * @param graph The TextureGraph
 */
static void box_texture_graph_areas(
    box_texture_graph_build_t *b,
    const TextureGraph *graph)
{
    int32_t i, width, height, count = ecs_vec_count(&b->areas);
    int32_t apron = count ? box_texture_graph_apron(b) : 0;
    box_texture_capped_size(b->world, b->t, graph->width, graph->height, &width, &height);
    double area[4] = {
        b->origin[0] - apron * (double)b->spacing[0],
        b->origin[1] - apron * (double)b->spacing[1],
        b->origin[0] + (width - 1 + apron) * (double)b->spacing[0],
        b->origin[1] + (height - 1 + apron) * (double)b->spacing[1]
    };
    for (i = 0; i < count && !b->walk.error; i ++) {
        const box_texture_graph_node_t *node = ecs_vec_get_t(&b->nodes, box_texture_graph_node_t,
            *ecs_vec_get_t(&b->areas, int32_t, i));
        const box_texture_node_kind_t *kind = box_texture_node_kind(b->t, node->kind);
        const uint8_t *ptr = ecs_get_id(b->world, node->entity, kind->component);
        box_texture_graph_array(b, node->entity, kind, ptr,
            ecs_vec_get_t(&b->params, uint8_t, node->params), b->origin, area);
    }
}

/** Compile the walk of a build into a graph with its hashes.
 *
 * @param b The build
 * @param graph The TextureGraph
 * @return The compiled graph, owned by the caller
 */
static box_texture_graph_t* box_texture_graph_compile(
    box_texture_graph_build_t *b,
    const TextureGraph *graph)
{
    box_texture_graph_t *result = ecs_os_calloc_t(box_texture_graph_t);
    int32_t i, node_bytes = ecs_vec_count(&b->params);
    box_texture_capped_size(b->world, b->t, graph->width, graph->height, &result->width,
        &result->height);
    result->domain = graph->domain;
    if (graph->domain == DomainSphere) {
        box_texture_graph_region(graph, result->region);
    }

    if (graph->domain == DomainWorld) {
        result->origin[0] = b->origin[0];
        result->origin[1] = b->origin[1];
        result->spacing[0] = b->spacing[0];
        result->spacing[1] = b->spacing[1];
        result->apron = box_texture_graph_apron(b);
        if (ecs_vec_count(&b->window)) {
            ecs_os_memcpy(ecs_vec_grow_t(NULL, &b->params, uint8_t,
                ecs_vec_count(&b->window)), ecs_vec_first(&b->window),
                ecs_vec_count(&b->window));
        }
    }

    for (i = 0; i < ecs_vec_count(&b->nodes); i ++) {
        box_texture_graph_node_t *node = ecs_vec_get_t(&b->nodes, box_texture_graph_node_t, i);
        node->window = node->window >= 0 ? node_bytes + node->window : 0;
    }

    result->format = graph->format;
    result->rate = graph->rate > 0 ? graph->rate : 0;
    result->interpolate = graph->interpolate;
    result->priority = graph->priority;
    result->node_count = ecs_vec_count(&b->nodes);
    result->nodes = ecs_os_memdup(ecs_vec_first(&b->nodes),
        result->node_count * ECS_SIZEOF(box_texture_graph_node_t));
    int32_t fixed = ecs_vec_count(&b->params), bytes = ecs_vec_count(&b->elements);
    result->param_size = fixed + bytes;
    if (result->param_size) {
        result->params = ecs_os_malloc_n(uint8_t, result->param_size);
        ecs_os_memcpy(result->params, ecs_vec_first(&b->params), fixed);
        if (bytes) {
            ecs_os_memcpy(result->params + fixed, ecs_vec_first(&b->elements), bytes);
        }
    }

    result->texture_count = ecs_vec_count(&b->textures);
    result->textures = result->texture_count
        ? ecs_os_memdup(ecs_vec_first(&b->textures),
            result->texture_count * ECS_SIZEOF(box_texture_graph_texture_t))
        : NULL;
    result->structure_hash = box_hash_bytes(BOX_HASH_SEED,
        &result->node_count, ECS_SIZEOF(int32_t));
    result->param_hash = BOX_HASH_SEED;
    for (i = 0; i < result->node_count; i ++) {
        box_texture_graph_node_t *node = &result->nodes[i];
        const box_texture_node_kind_t *kind = box_texture_node_kind(b->t, node->kind);
        uint64_t h = BOX_HASH_SEED;
        if (kind->array.name) {
            uint8_t *params = result->params + node->params;
            uint32_t *header = (uint32_t*)(params + kind->array_header);
            uint32_t first = (uint32_t)fixed / 16u + header[0];
            size_t size = (size_t)header[1] * (size_t)kind->array.stride * 16;
            header[0] = 0;
            h = box_graph_hash(h, params, (size_t)node->param_size);
            header[0] = first;
            h = box_graph_hash(h, result->params + first * 16u, size);
        } else if (node->param_size) {
            h = box_graph_hash(h, result->params + node->params, (size_t)node->param_size);
        }

        if (graph->domain == DomainWorld && kind->window_size) {
            h = box_graph_hash(h, result->params + node->window,
                (size_t)kind->window_size * 16);
        }

        node->param_hash = h;
        result->param_hash = box_hash_bytes(result->param_hash, &h, ECS_SIZEOF(uint64_t));
        result->structure_hash = box_hash_bytes(result->structure_hash, &node->kind,
            ECS_SIZEOF(int32_t));
        result->structure_hash = box_hash_bytes(result->structure_hash, &node->output,
            ECS_SIZEOF(node->output));
        result->structure_hash = box_hash_bytes(result->structure_hash, node->inputs,
            ECS_SIZEOF(node->inputs));
        result->structure_hash = box_hash_bytes(result->structure_hash, &node->texture,
            ECS_SIZEOF(int32_t));
        result->structure_hash = box_hash_bytes(result->structure_hash, &node->window,
            ECS_SIZEOF(int32_t));
    }

    return result;
}

box_texture_graph_build_t* box_texture_graph_make(
    ecs_world_t *world,
    box_textures_t *t)
{
    box_texture_graph_build_t *b = ecs_os_calloc_t(box_texture_graph_build_t);
    b->walk.world = world;
    b->walk.what = "texture graph";
    b->world = world;
    b->t = t;
    b->domain = DomainPlane;
    ecs_vec_init_t(NULL, &b->window, uint8_t, 0);
    ecs_vec_init_t(NULL, &b->elements, uint8_t, 0);
    ecs_vec_init_t(NULL, &b->areas, int32_t, 0);
    ecs_vec_init_t(NULL, &b->nodes, box_texture_graph_node_t, 0);
    ecs_vec_init_t(NULL, &b->params, uint8_t, 0);
    ecs_vec_init_t(NULL, &b->textures, box_texture_graph_texture_t, 0);

    return b;
}

int32_t box_texture_graph_make_node(
    box_texture_graph_build_t *b,
    ecs_entity_t component,
    const void *value,
    const int32_t *inputs)
{
    const box_texture_node_kind_t *kind = box_graph_kind_of(&b->t->node_kinds, component);
    int32_t none[BOX_TEXTURE_NODE_INPUTS] = { -1, -1, -1, -1 };
    ecs_assert(kind != NULL, ECS_INVALID_PARAMETER, NULL);

    return box_texture_graph_append(b, 0, kind, value, inputs ? inputs : none, -1);
}

box_texture_graph_t* box_texture_graph_make_end(
    box_texture_graph_build_t *b,
    const TextureGraph *graph,
    char **error)
{
    box_texture_graph_t *result = NULL;
    if (!b->walk.error) {
        box_texture_graph_areas(b, graph);
    }

    *error = b->walk.error;
    if (!b->walk.error) {
        result = box_texture_graph_compile(b, graph);
    }

    ecs_vec_fini_t(NULL, &b->areas, int32_t);
    ecs_vec_fini_t(NULL, &b->nodes, box_texture_graph_node_t);
    ecs_vec_fini_t(NULL, &b->params, uint8_t);
    ecs_vec_fini_t(NULL, &b->textures, box_texture_graph_texture_t);
    ecs_vec_fini_t(NULL, &b->window, uint8_t);
    ecs_vec_fini_t(NULL, &b->elements, uint8_t);
    ecs_os_free(b);

    return result;
}

/** Check whether two compiled graphs make the same image. The backend evaluates a graph again
 * when an image it samples changes, without a new revision; a graph whose image a CPU copy
 * depends on (box_texture_graph_copied) makes a new revision instead, as the copy is of one.
 *
 * @param a The first graph
 * @param b The second graph
 * @param copied A CPU copy depends on the graph, so the revisions of the images it samples count
 * @return Whether their size, domain, range, format, rate, interpolation, structure,
 * parameters and sampled textures are the same
 */
static bool box_texture_graph_same(
    const box_texture_graph_t *a,
    const box_texture_graph_t *b,
    bool copied)
{
    bool result = a->width == b->width && a->height == b->height && a->domain == b->domain &&
        !ecs_os_memcmp(a->region, b->region, ECS_SIZEOF(a->region)) &&
        a->origin[0] == b->origin[0] && a->origin[1] == b->origin[1] &&
        a->spacing[0] == b->spacing[0] && a->spacing[1] == b->spacing[1] &&
        a->apron == b->apron &&
        a->format == b->format && a->rate == b->rate &&
        a->interpolate == b->interpolate && a->priority == b->priority &&
        a->structure_hash == b->structure_hash &&
        a->param_hash == b->param_hash && a->node_count == b->node_count &&
        a->param_size == b->param_size && a->texture_count == b->texture_count &&
        (!a->param_size || !ecs_os_memcmp(a->params, b->params, a->param_size));
    int32_t i;
    for (i = 0; result && i < a->texture_count; i ++) {
        result = a->textures[i].entity == b->textures[i].entity &&
            (!copied || a->textures[i].revision == b->textures[i].revision) &&
            a->textures[i].linear == b->textures[i].linear;
    }

    return result;
}

/** Check whether the CPU copy of a graph, or of a graph that samples its image directly or
 * through others, wants a new revision of the graph whenever an image it samples changes.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param e The texture entity
 * @param depth Graphs sampled on the way, which ends the search past
 * BOX_TEXTURE_GRAPH_COPY_DEPTH
 * @return Whether one does
 */
static bool box_texture_graph_copied(
    const ecs_world_t *world,
    const box_textures_t *t,
    ecs_entity_t e,
    int32_t depth)
{
    int32_t i, count;
    bool result = ecs_has(world, e, TextureReadback);
    const ecs_entity_t *readers = result || depth >= BOX_TEXTURE_GRAPH_COPY_DEPTH ? NULL
        : box_graph_reach_graphs(&t->reach, e, &count);
    for (i = 0; readers && !result && i < count; i ++) {
        result = readers[i] != e && box_texture_graph_copied(world, t, readers[i], depth + 1);
    }

    return result;
}

/** Check whether the backend of a world evaluates the graphs and reports their outcome, so
 * a graph is ready once its image was written: the GPU backend, unless its device failed.
 *
 * @param world The world or a stage
 * @return Whether Texture and TextureStatus wait for the outcome of the backend
 */
static bool box_texture_graph_deferred(
    ecs_world_t *world)
{
    box_render_gpu_device_t device;

    return box_render_gpu_device(world, &device) && !device.failed;
}

void box_texture_graph_prepare(
    ecs_world_t *world,
    const TextureGraph *desc)
{
    box_textures_t *t = box_textures_get(world);
    if (!t || !box_texture_graph_deferred(world)) {
        goto done;
    }

    box_texture_graph_build_t *b = box_texture_graph_make(world, t);
    b->prepare = true;
    b->domain = desc->domain;
    b->walk.kinds = &t->node_kinds;
    b->walk.node = box_texture_graph_node;
    b->walk.result_size = ECS_SIZEOF(int32_t);
    b->walk.incomplete = &box_texture_graph_incomplete;
    b->walk.limit = BOX_TEXTURE_GRAPH_NODES;
    b->walk.substitute = desc->substitute;
    b->walk.substitute_with = desc->substitute_with;
    if (desc->domain == DomainWorld) {
        box_texture_graph_window(desc, desc->width, desc->height, b->origin, b->spacing);
    }

    int32_t output;
    char *error = NULL;
    box_graph_walk_state_t state = box_graph_walk_run(&b->walk, desc->output, &output);
    box_texture_graph_t *program = box_texture_graph_make_end(b, desc, &error);
    ecs_os_free(error);
    if (state != BOX_GRAPH_WALK_OK || !program) {
        box_texture_graph_free(program);
        goto done;
    }

    *ecs_vec_append_t(NULL, &t->graph_programs, box_texture_graph_t*) = program;
done:
    return;
}

void box_texture_graph_queue(
    box_textures_t *t,
    box_texture_t *tex)
{
    if (!tex->graph_queued) {
        tex->graph_queued = true;
        *ecs_vec_append_t(NULL, &t->graph_queued, ecs_entity_t) = tex->entity;
    }
}

/** Take the graph of a texture from the backend, whose image is read from its file instead:
 * a graph in the queue is not sent and a sent one is destroyed.
 *
 * @param t The registry
 * @param tex The texture
 */
static void box_texture_graph_unsend(
    box_textures_t *t,
    box_texture_t *tex)
{
    tex->graph_queued = false;
    if (tex->graph_sent && tex->handle) {
        *ecs_vec_append_t(NULL, &t->graph_released, uint32_t) = tex->handle;
    }

    tex->graph_sent = false;
    if (tex->graph_awaited) {
        tex->graph_awaited = false;
        t->graph_awaited --;
    }
}

void box_texture_graph_evaluate(
    box_textures_t *t,
    box_texture_t *tex)
{
    if (!tex->graph || !tex->graph_cached) {
        goto done;
    }

    tex->graph_cached = false;
    ecs_os_free(tex->pixels);
    tex->pixels = NULL;
    if (tex->cache) {
        tex->cache->write = false;
    }

    box_texture_graph_queue(t, tex);
done:
    return;
}

/** Take a compiled graph into the entry of its texture and queue it for the backend, unless
 * it makes the image the backend already has or its image is read from its file.
 *
 * With a backend that evaluates the graphs the texture stays loading until the outcome of its
 * evaluation arrives from the render extract, else it is ready at once.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param e The texture entity
 * @param graph The compiled graph, takes ownership
 */
static void box_texture_graph_accept(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t e,
    box_texture_graph_t *graph)
{
    box_texture_t *tex = box_texture_entry(t, e);
    int32_t revision = box_texture_revision(world, e);
    bool deferred = box_texture_graph_deferred(world);
    if (tex->graph && box_texture_graph_same(tex->graph, graph,
        box_texture_graph_copied(world, t, e, 0)))
    {
        box_texture_graph_free(graph);
        box_texture_status(world, e, tex->graph_pending ? LoadPending : LoadReady,
            revision, NULL);
        goto done;
    }

    box_texture_graph_free(tex->graph);
    tex->graph = graph;
    if (graph->texture_count && !tex->graph_sampling) {
        tex->graph_sampling = true;
        *ecs_vec_append_t(NULL, &t->graph_sampling, ecs_entity_t) = e;
    }

    tex->width = graph->width;
    tex->height = graph->height;
    tex->single_channel = graph->format == GraphSingle;
    tex->graph_serial ++;
    tex->graph_pending = deferred;
    if (tex->graph_cached) {
        tex->graph_cached = false;
        ecs_os_free(tex->pixels);
        tex->pixels = NULL;
    }

    if (!deferred) {
        box_texture_cache_free(tex->cache);
        tex->cache = NULL;
    } else if (box_texture_cache_load(world, t, tex)) {
        box_texture_graph_unsend(t, tex);
        box_texture_status(world, e, LoadPending, revision, NULL);
        goto done;
    }

    box_texture_graph_queue(t, tex);
    if (deferred) {
        box_texture_status(world, e, LoadPending, revision, NULL);
        goto done;
    }

    ecs_set(world, e, Texture, { .width = graph->width, .height = graph->height });
    box_texture_status(world, e, LoadReady, revision + 1, NULL);
done:
    return;
}

/** Build the TextureGraph of a texture: walk it from its output, check it and compile it.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param e The texture entity
 * @param wait Wait a frame for a node without a node component instead of failing
 */
static void box_texture_graph_build(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t e,
    bool wait)
{
    const TextureGraph *graph = ecs_get(world, e, TextureGraph);
    box_texture_t *tex = box_texture_entry(t, e);
    box_texture_graph_build_t b = {
        .walk = {
            .world = world, .kinds = &t->node_kinds, .what = "texture graph", .graph = e,
            .node = box_texture_graph_node, .result_size = ECS_SIZEOF(int32_t),
            .incomplete = &box_texture_graph_incomplete, .limit = BOX_TEXTURE_GRAPH_NODES,
            .wait = wait, .reached = &tex->reached, .substitute = graph->substitute,
            .substitute_with = graph->substitute_with
        },
        .world = world, .t = t, .domain = graph->domain
    };
    box_graph_walk_state_t state;
    int32_t output;
    tex->graph_dirty = false;
    tex->graph_waiting = false;
    if (ecs_has(world, e, TexturePath) || ecs_has(world, e, TextureGen)) {
        box_texture_load(world, t, e);
        goto done;
    }

    if (graph->domain == DomainWorld) {
        int32_t width, height;
        box_texture_capped_size(world, t, graph->width, graph->height, &width, &height);
        box_texture_graph_window(graph, width, height, b.origin, b.spacing);
    }

    ecs_vec_init_t(NULL, &b.window, uint8_t, 0);
    ecs_vec_init_t(NULL, &b.elements, uint8_t, 0);
    ecs_vec_init_t(NULL, &b.areas, int32_t, 0);
    ecs_vec_init_t(NULL, &b.nodes, box_texture_graph_node_t, 0);
    ecs_vec_init_t(NULL, &b.params, uint8_t, 0);
    ecs_vec_init_t(NULL, &b.textures, box_texture_graph_texture_t, 0);
    box_graph_reach_drop(&t->reach, tex->entity, &tex->reached);
    ecs_vec_clear(&tex->reached);
    state = box_graph_walk_run(&b.walk, graph->output, &output);
    box_graph_reach_add(&t->reach, e, &tex->reached);
    if (state == BOX_GRAPH_WALK_OK) {
        box_texture_graph_areas(&b, graph);
        state = b.walk.error ? BOX_GRAPH_WALK_ERROR : state;
    }

    if (state == BOX_GRAPH_WALK_ERROR) {
        box_texture_fail(world, t, e, b.walk.error);
    } else if (state == BOX_GRAPH_WALK_WAIT) {
        tex->graph_waiting = true;
        box_texture_graph_list(t, tex);
        box_texture_status(world, e, LoadPending, box_texture_revision(world, e), NULL);
    } else if (state == BOX_GRAPH_WALK_HOLD) {
        box_texture_status(world, e, LoadPending, box_texture_revision(world, e), NULL);
    } else {
        box_texture_graph_accept(world, t, e, box_texture_graph_compile(&b, graph));
    }

    ecs_os_free(b.walk.error);
    ecs_vec_fini_t(NULL, &b.nodes, box_texture_graph_node_t);
    ecs_vec_fini_t(NULL, &b.params, uint8_t);
    ecs_vec_fini_t(NULL, &b.textures, box_texture_graph_texture_t);
    ecs_vec_fini_t(NULL, &b.window, uint8_t);
    ecs_vec_fini_t(NULL, &b.elements, uint8_t);
    ecs_vec_fini_t(NULL, &b.areas, int32_t);
done:
    return;
}

/** Load the textures whose source component was removed, then build the graphs that changed,
 * and fail the ones that waited a frame for a node without a node component.
 *
 * The graphs come from the list their marks put them in, so a frame without one looks at none.
 * A graph held by a sampled texture without an image is marked again by the status of that
 * texture, or by the SurfaceStatus of the surface that renders into it.
 *
 * @param it The iterator of the system
 */
static void BoxTextureGraphBuild(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->stage;
    box_textures_t *t = box_textures_get(world);
    ecs_vec_t build;
    int32_t i, count;
    if (!t || (!ecs_vec_count(&t->reload) && !ecs_vec_count(&t->graph_build))) {
        goto done;
    }

    ecs_vec_init_t(NULL, &build, ecs_entity_t, 0);
    count = ecs_vec_count(&t->reload);
    for (i = 0; i < count; i ++) {
        *ecs_vec_append_t(NULL, &build, ecs_entity_t) =
            *ecs_vec_get_t(&t->reload, ecs_entity_t, i);
    }

    ecs_vec_clear(&t->reload);
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&build, ecs_entity_t, i);
        if (ecs_is_alive(world, e)) {
            box_texture_load(world, t, e);
        }
    }

    ecs_vec_clear(&build);
    t->graph_pass ++;
    count = ecs_vec_count(&t->graph_build);
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&t->graph_build, ecs_entity_t, i);
        box_texture_t *tex = box_texture_entry(t, e);
        if (!tex || tex->graph_pass == t->graph_pass) {
            continue;
        }

        tex->graph_pass = t->graph_pass;
        tex->graph_listed = false;
        if (tex->graph_dirty || tex->graph_waiting) {
            *ecs_vec_append_t(NULL, &build, ecs_entity_t) = e;
        }
    }

    ecs_vec_clear(&t->graph_build);
    count = ecs_vec_count(&build);
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&build, ecs_entity_t, i);
        box_texture_t *tex = box_texture_entry(t, e);
        if (!tex) {
            continue;
        }

        bool wait = !tex->graph_waiting;
        if (!ecs_is_alive(world, e) || !ecs_has(world, e, TextureGraph)) {
            tex->graph_dirty = false;
            tex->graph_waiting = false;
            continue;
        }

        box_texture_graph_build(world, t, e, wait);
    }

    ecs_vec_fini_t(NULL, &build, ecs_entity_t);
done:
    return;
}

void box_texture_graphs_init(
    ecs_world_t *world,
    box_textures_t *t)
{
    box_graph_kinds_init(&t->node_kinds, box_texture_node_kind_strings_free);
    ecs_vec_init_t(NULL, &t->graph_programs, box_texture_graph_t*, 0);
    ecs_vec_init_t(NULL, &t->graph_queued, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &t->graph_released, uint32_t, 0);
    ecs_vec_init_t(NULL, &t->reload, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &t->graph_build, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &t->graph_sampling, ecs_entity_t, 0);
    box_graph_reach_init(&t->reach);
    box_texture_nodes_register(world);
    ecs_observer(world, {
        .entity = ecs_entity(world, {
            .name = "SurfaceStatus",
            .parent = ecs_lookup_child(world, ecs_get_scope(world), "graph")
        }),
        .query.terms = {{ .id = ecs_id(SurfaceStatus), .inout = EcsIn }},
        .events = { EcsOnSet },
        .callback = BoxTextureSurfaceStatus
    });
    ecs_system(world, {
        .entity = ecs_entity(world, {
            .name = "Build",
            .parent = ecs_lookup_child(world, ecs_get_scope(world), "graph")
        }),
        .phase = EcsOnStore,
        .run = BoxTextureGraphBuild
    });
}
