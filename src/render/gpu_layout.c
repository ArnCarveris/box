/**
 * @file render/gpu_layout.c
 * @brief Bind group layouts, pipeline layouts and the binds of the webgpu backend, which bind
 * every pipeline only the sampled textures its shader uses.
 *
 * WebGPU validates every stage of a pipeline layout against maxSampledTexturesPerShaderStage,
 * 16 by default. The view group and the material groups together declare more than that, while
 * every shader samples fewer. The binds track the pipeline and groups of each encoder.
 */

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** Encoders whose binds are tracked at once on a thread */
#define BOX_GPU_BIND_ENCODERS (4)

/** The entries of a bind group layout and the sampled textures they declare */
typedef struct box_gpu_layout_entries_t {
    WGPUBindGroupLayoutEntry *entries; /**< The entries */
    int32_t count;                  /**< Entries */
    uint64_t bindings;              /**< Bit per binding */
    uint64_t textures;              /**< Bit per binding of a sampled texture */
    uint32_t sampled[3];            /**< Sampled textures visible to the vertex, fragment and
                                     *   compute stage */
    uint32_t uniforms[3];           /**< Uniform buffers visible to those stages */
    bool reducible;                 /**< Pipelines bind only the textures their shader uses */
} box_gpu_layout_entries_t;

/** A bind group layout with the sampled textures of a reducible layout a pipeline uses */
typedef struct box_gpu_layout_cut_t {
    WGPUBindGroupLayout full;       /**< The reducible layout */
    uint64_t textures;              /**< Bindings of its sampled textures the layout has */
    WGPUBindGroupLayout layout;     /**< The layout, referenced */
} box_gpu_layout_cut_t;

/** The pipeline layout of the pipelines of a box_gpu_layout_t that use the same textures */
typedef struct box_gpu_layout_reduced_t {
    const box_gpu_layout_t *layout; /**< The layouts of the pipelines */
    uint64_t textures[BOX_GPU_LAYOUT_GROUPS]; /**< Sampled textures of each group it has */
    WGPUBindGroupLayout groups[BOX_GPU_LAYOUT_GROUPS]; /**< Layout of each group it has */
    WGPUPipelineLayout pipeline_layout; /**< The pipeline layout, referenced */
} box_gpu_layout_reduced_t;

/** A bind group with the entries of a bind group of a reducible layout that a reduced layout
 * has */
typedef struct box_gpu_layout_subset_t {
    WGPUBindGroupLayout layout;     /**< The reduced layout */
    WGPUBindGroup group;            /**< The group, referenced */
} box_gpu_layout_subset_t;

/** A bind group of a reducible layout and its subsets */
typedef struct box_gpu_layout_family_t {
    WGPUBindGroup group;            /**< The group */
    WGPUBindGroupLayout layout;     /**< Its layout */
    WGPUBindGroupEntry *entries;    /**< Its entries, referencing the bound objects, whose
                                     *   handles a subset made later binds */
    int32_t count;                  /**< Entries */
    ecs_vec_t subsets;              /**< box_gpu_layout_subset_t */
} box_gpu_layout_family_t;

/** The layouts of a backend and the groups of reducible layouts */
struct box_gpu_layouts_t {
    WGPUDevice device;              /**< The device */
    ecs_map_t entries;              /**< WGPUBindGroupLayout to box_gpu_layout_entries_t* */
    ecs_vec_t layouts;              /**< box_gpu_layout_t*, their layouts referenced */
    ecs_vec_t cuts;                 /**< box_gpu_layout_cut_t */
    ecs_vec_t reduced;              /**< box_gpu_layout_reduced_t* */
    ecs_map_t pipeline_layouts;     /**< WGPUPipelineLayout to box_gpu_layout_reduced_t* */
    ecs_map_t pipelines;            /**< Pipeline to box_gpu_layout_reduced_t* */
    ecs_map_t families;             /**< WGPUBindGroup to box_gpu_layout_family_t* */
};

/** The pipeline and the groups of reducible layouts bound to an encoder */
typedef struct box_gpu_bind_state_t {
    const void *encoder;            /**< The encoder, NULL for none */
    const box_gpu_layout_reduced_t *reduced; /**< Layout of its pipeline, NULL for a pipeline
                                     *   without a reduced layout */
    box_gpu_layout_family_t *families[BOX_GPU_LAYOUT_GROUPS]; /**< Group of a reducible layout
                                     *   bound at each index, NULL for another group */
    WGPUBindGroup bound[BOX_GPU_LAYOUT_GROUPS]; /**< The group or subset bound for it */
    uint32_t offsets[BOX_GPU_LAYOUT_GROUPS][BOX_GPU_LAYOUT_OFFSETS]; /**< Its dynamic offsets */
    uint32_t counts[BOX_GPU_LAYOUT_GROUPS]; /**< Dynamic offsets of each group */
    int64_t used;                   /**< Bind of the last use */
} box_gpu_bind_state_t;

/** The binds of the encoders a thread records */
typedef struct box_gpu_binds_t {
    box_gpu_layouts_t *layouts;     /**< Layouts of the backend of the thread, NULL for none */
    box_gpu_bind_state_t states[BOX_GPU_BIND_ENCODERS]; /**< The encoders */
    int64_t clock;                  /**< Binds made */
} box_gpu_binds_t;

/** The binds of this thread */
static BOX_GPU_THREAD_LOCAL box_gpu_binds_t box_gpu_binds;

/** Get the layouts of a backend, created on first use, and make them the layouts of the binds
 * of this thread.
 *
 * @param gpu The backend
 * @return The layouts
 */
static box_gpu_layouts_t* box_gpu_layouts_get(
    box_gpu_t *gpu)
{
    box_gpu_layouts_t *l = gpu->layouts;
    if (!l) {
        l = ecs_os_calloc_t(box_gpu_layouts_t);
        l->device = gpu->device;
        ecs_map_init(&l->entries, NULL);
        ecs_map_init(&l->pipeline_layouts, NULL);
        ecs_map_init(&l->pipelines, NULL);
        ecs_map_init(&l->families, NULL);
        ecs_vec_init_t(NULL, &l->layouts, box_gpu_layout_t*, 0);
        ecs_vec_init_t(NULL, &l->cuts, box_gpu_layout_cut_t, 0);
        ecs_vec_init_t(NULL, &l->reduced, box_gpu_layout_reduced_t*, 0);
        gpu->layouts = l;
    }

    box_gpu_binds.layouts = l;

    return l;
}

/** Get the entries of a bind group layout of the backend.
 *
 * @param l The layouts
 * @param layout The bind group layout
 * @return The entries, NULL for a layout made without box_gpu_bind_layout_create
 */
static box_gpu_layout_entries_t* box_gpu_layout_entries(
    box_gpu_layouts_t *l,
    WGPUBindGroupLayout layout)
{
    return ecs_map_get_deref(&l->entries, box_gpu_layout_entries_t,
        (uint64_t)(uintptr_t)layout);
}

/** Test whether a bind group layout entry is a sampled texture.
 *
 * @param e The entry
 * @return Whether it is
 */
static bool box_gpu_layout_sampled(
    const WGPUBindGroupLayoutEntry *e)
{
    return e->texture.sampleType != WGPUTextureSampleType_BindingNotUsed &&
        e->texture.sampleType != WGPUTextureSampleType_Undefined;
}

/** Create a bind group layout and remember its entries.
 *
 * @param gpu The backend
 * @param desc The layout
 * @param reducible Whether pipelines bind only the textures their shader uses
 * @return The layout
 */
static WGPUBindGroupLayout box_gpu_bind_layout_new(
    box_gpu_t *gpu,
    const WGPUBindGroupLayoutDescriptor *desc,
    bool reducible)
{
    box_gpu_layouts_t *l = box_gpu_layouts_get(gpu);
    WGPUBindGroupLayout result = wgpuDeviceCreateBindGroupLayout(gpu->device, desc);
    box_gpu_layout_entries_t *e = NULL;
    int32_t i;
    if (!result) {
        goto done;
    }

    e = box_gpu_layout_entries(l, result);
    if (e) {
        ecs_os_free(e->entries);
        ecs_os_memset_t(e, 0, box_gpu_layout_entries_t);
    } else {
        e = ecs_os_calloc_t(box_gpu_layout_entries_t);
        ecs_map_insert_ptr(&l->entries, (uint64_t)(uintptr_t)result, e);
    }

    e->count = (int32_t)desc->entryCount;
    e->entries = e->count ? ecs_os_memdup_n(desc->entries, WGPUBindGroupLayoutEntry, e->count)
        : NULL;
    e->reducible = reducible;
    for (i = 0; i < e->count; i ++) {
        const WGPUBindGroupLayoutEntry *entry = &e->entries[i];
        ecs_assert(entry->binding < 64, ECS_INVALID_PARAMETER, NULL);
        e->bindings |= 1ull << entry->binding;
        if (entry->buffer.type == WGPUBufferBindingType_Uniform) {
            e->uniforms[0] += (entry->visibility & WGPUShaderStage_Vertex) != 0;
            e->uniforms[1] += (entry->visibility & WGPUShaderStage_Fragment) != 0;
            e->uniforms[2] += (entry->visibility & WGPUShaderStage_Compute) != 0;
        }

        if (!box_gpu_layout_sampled(entry)) {
            continue;
        }

        e->textures |= 1ull << entry->binding;
        e->sampled[0] += (entry->visibility & WGPUShaderStage_Vertex) != 0;
        e->sampled[1] += (entry->visibility & WGPUShaderStage_Fragment) != 0;
        e->sampled[2] += (entry->visibility & WGPUShaderStage_Compute) != 0;
    }

done:
    return result;
}

WGPUBindGroupLayout box_gpu_bind_layout_create(
    box_gpu_t *gpu,
    const WGPUBindGroupLayoutDescriptor *desc)
{
    return box_gpu_bind_layout_new(gpu, desc, false);
}

WGPUBindGroupLayout box_gpu_bind_layout_reducible(
    box_gpu_t *gpu,
    const WGPUBindGroupLayoutDescriptor *desc)
{
    return box_gpu_bind_layout_new(gpu, desc, true);
}

WGPUPipelineLayout box_gpu_pipeline_layout_create(
    box_gpu_t *gpu,
    const WGPUPipelineLayoutDescriptor *desc)
{
    static const char *stages[3] = { "vertex", "fragment", "compute" };
    box_gpu_layouts_t *l = box_gpu_layouts_get(gpu);
    uint32_t sampled[3] = {0}, uniforms[3] = {0};
    size_t g;
    int32_t s;
    for (g = 0; g < desc->bindGroupLayoutCount; g ++) {
        const box_gpu_layout_entries_t *e = desc->bindGroupLayouts[g]
            ? box_gpu_layout_entries(l, desc->bindGroupLayouts[g]) : NULL;
        ecs_assert(e || !desc->bindGroupLayouts[g], ECS_INVALID_PARAMETER,
            "bind group layout not made with box_gpu_bind_layout_create");
        for (s = 0; e && s < 3; s ++) {
            sampled[s] += e->sampled[s];
            uniforms[s] += e->uniforms[s];
        }
    }

    for (s = 0; s < 3; s ++) {
        ecs_assert(sampled[s] <= BOX_GPU_SAMPLED_TEXTURES, ECS_INVALID_OPERATION,
            "pipeline layout has %u sampled textures in the %s stage, above %u",
            sampled[s], stages[s], BOX_GPU_SAMPLED_TEXTURES);
        ecs_assert(uniforms[s] <= BOX_GPU_UNIFORM_BUFFERS, ECS_INVALID_OPERATION,
            "pipeline layout has %u uniform buffers in the %s stage, above %u",
            uniforms[s], stages[s], BOX_GPU_UNIFORM_BUFFERS);
    }

    (void)stages;

    return wgpuDeviceCreatePipelineLayout(gpu->device, desc);
}

const box_gpu_layout_t* box_gpu_layout_get(
    box_gpu_t *gpu,
    const WGPUBindGroupLayout *groups,
    int32_t count)
{
    box_gpu_layouts_t *l = box_gpu_layouts_get(gpu);
    box_gpu_layout_t *result = NULL;
    int32_t i;
    ecs_assert(count > 0 && count <= BOX_GPU_LAYOUT_GROUPS, ECS_INVALID_PARAMETER, NULL);
    for (i = 0; i < ecs_vec_count(&l->layouts); i ++) {
        box_gpu_layout_t *layout = *ecs_vec_get_t(&l->layouts, box_gpu_layout_t*, i);
        if (layout->count == count &&
            !ecs_os_memcmp(layout->groups, groups, count * ECS_SIZEOF(WGPUBindGroupLayout)))
        {
            result = layout;
            goto done;
        }
    }

    result = ecs_os_calloc_t(box_gpu_layout_t);
    result->count = count;
    for (i = 0; i < count; i ++) {
        result->groups[i] = groups[i];
        wgpuBindGroupLayoutAddRef(groups[i]);
    }

    *ecs_vec_append_t(NULL, &l->layouts, box_gpu_layout_t*) = result;
done:
    return result;
}

/** Get the layout with the sampled textures of a reducible layout a pipeline uses.
 *
 * @param gpu The backend
 * @param full The reducible layout
 * @param textures Bindings of the sampled textures to keep
 * @return The layout, the reducible layout itself when it keeps all of them
 */
static WGPUBindGroupLayout box_gpu_layout_cut(
    box_gpu_t *gpu,
    WGPUBindGroupLayout full,
    uint64_t textures)
{
    box_gpu_layouts_t *l = gpu->layouts;
    const box_gpu_layout_entries_t *e = box_gpu_layout_entries(l, full);
    WGPUBindGroupLayoutEntry entries[64];
    WGPUBindGroupLayout result = full;
    int32_t i, count = 0;
    ecs_assert(e->count <= 64, ECS_INVALID_PARAMETER, NULL);
    if (textures == e->textures) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&l->cuts); i ++) {
        const box_gpu_layout_cut_t *c = ecs_vec_get_t(&l->cuts, box_gpu_layout_cut_t, i);
        if (c->full == full && c->textures == textures) {
            result = c->layout;
            goto done;
        }
    }

    for (i = 0; i < e->count; i ++) {
        const WGPUBindGroupLayoutEntry *entry = &e->entries[i];
        if (!box_gpu_layout_sampled(entry) || (textures & (1ull << entry->binding))) {
            entries[count ++] = *entry;
        }
    }

    result = box_gpu_bind_layout_create(gpu, &(WGPUBindGroupLayoutDescriptor){
        .entryCount = (size_t)count,
        .entries = entries
    });
    *ecs_vec_append_t(NULL, &l->cuts, box_gpu_layout_cut_t) = (box_gpu_layout_cut_t){
        .full = full,
        .textures = textures,
        .layout = result
    };
done:
    return result;
}

WGPUPipelineLayout box_gpu_layout_pipeline(
    box_gpu_t *gpu,
    const box_gpu_layout_t *layout,
    const box_gpu_layout_use_t *use)
{
    box_gpu_layouts_t *l = box_gpu_layouts_get(gpu);
    box_gpu_layout_reduced_t *r = NULL;
    uint64_t textures[BOX_GPU_LAYOUT_GROUPS] = {0};
    int32_t i;
    for (i = 0; i < layout->count; i ++) {
        const box_gpu_layout_entries_t *e = box_gpu_layout_entries(l, layout->groups[i]);
        ecs_assert(e != NULL, ECS_INVALID_PARAMETER,
            "bind group layout not made with box_gpu_bind_layout_create");
        textures[i] = e->textures;
        if (e->reducible && use) {
            textures[i] &= use->bindings[i];
        }
    }

    for (i = 0; i < ecs_vec_count(&l->reduced); i ++) {
        r = *ecs_vec_get_t(&l->reduced, box_gpu_layout_reduced_t*, i);
        if (r->layout == layout && !ecs_os_memcmp(r->textures, textures, ECS_SIZEOF(textures))) {
            goto done;
        }
    }

    r = ecs_os_calloc_t(box_gpu_layout_reduced_t);
    r->layout = layout;
    ecs_os_memcpy(r->textures, textures, ECS_SIZEOF(textures));
    for (i = 0; i < layout->count; i ++) {
        r->groups[i] = box_gpu_layout_cut(gpu, layout->groups[i], textures[i]);
    }

    r->pipeline_layout = box_gpu_pipeline_layout_create(gpu, &(WGPUPipelineLayoutDescriptor){
        .bindGroupLayoutCount = (size_t)layout->count,
        .bindGroupLayouts = r->groups
    });
    *ecs_vec_append_t(NULL, &l->reduced, box_gpu_layout_reduced_t*) = r;
    ecs_map_insert_ptr(&l->pipeline_layouts, (uint64_t)(uintptr_t)r->pipeline_layout, r);
done:
    return r->pipeline_layout;
}

void box_gpu_layout_pipeline_add(
    box_gpu_t *gpu,
    const void *pipeline,
    WGPUPipelineLayout layout)
{
    box_gpu_layouts_t *l = gpu->layouts;
    box_gpu_layout_reduced_t *r = l && layout ? ecs_map_get_deref(&l->pipeline_layouts,
        box_gpu_layout_reduced_t, (uint64_t)(uintptr_t)layout) : NULL;
    if (r && pipeline) {
        *ecs_map_ensure(&l->pipelines, (uint64_t)(uintptr_t)pipeline) =
            (ecs_map_val_t)(uintptr_t)r;
    }
}

void box_gpu_layout_pipeline_remove(
    box_gpu_t *gpu,
    const void *pipeline)
{
    box_gpu_layouts_t *l = gpu->layouts;
    if (l && pipeline) {
        ecs_map_remove(&l->pipelines, (uint64_t)(uintptr_t)pipeline);
    }
}

void box_gpu_layout_group_add(
    box_gpu_t *gpu,
    WGPUBindGroup group,
    WGPUBindGroupLayout layout,
    const WGPUBindGroupEntry *entries,
    int32_t count)
{
    box_gpu_layouts_t *l = box_gpu_layouts_get(gpu);
    const box_gpu_layout_entries_t *e = box_gpu_layout_entries(l, layout);
    box_gpu_layout_family_t *f;
    int32_t i;
    if (!group || !e || !e->reducible) {
        goto done;
    }

    box_gpu_layout_group_remove(gpu, group);
    f = ecs_os_calloc_t(box_gpu_layout_family_t);
    f->group = group;
    f->layout = layout;
    f->count = count;
    f->entries = count ? ecs_os_memdup_n(entries, WGPUBindGroupEntry, count) : NULL;
    for (i = 0; i < count; i ++) {
        if (entries[i].buffer) {
            wgpuBufferAddRef(entries[i].buffer);
        }

        if (entries[i].sampler) {
            wgpuSamplerAddRef(entries[i].sampler);
        }

        if (entries[i].textureView) {
            wgpuTextureViewAddRef(entries[i].textureView);
        }
    }

    ecs_vec_init_t(NULL, &f->subsets, box_gpu_layout_subset_t, 0);
    ecs_map_insert_ptr(&l->families, (uint64_t)(uintptr_t)group, f);
done:
    return;
}

/** Release a group of a reducible layout and its subsets, and forget the binds of it.
 *
 * @param f The group
 */
static void box_gpu_layout_family_free(
    box_gpu_layout_family_t *f)
{
    int32_t i, g;
    for (i = 0; i < BOX_GPU_BIND_ENCODERS; i ++) {
        box_gpu_bind_state_t *s = &box_gpu_binds.states[i];
        for (g = 0; g < BOX_GPU_LAYOUT_GROUPS; g ++) {
            if (s->families[g] == f) {
                s->families[g] = NULL;
                s->bound[g] = NULL;
            }
        }
    }

    for (i = 0; i < ecs_vec_count(&f->subsets); i ++) {
        wgpuBindGroupRelease(ecs_vec_get_t(&f->subsets, box_gpu_layout_subset_t, i)->group);
    }

    for (i = 0; i < f->count; i ++) {
        WGPUBindGroupEntry *e = &f->entries[i];
        BOX_GPU_RELEASE(e->buffer, wgpuBufferRelease);
        BOX_GPU_RELEASE(e->sampler, wgpuSamplerRelease);
        BOX_GPU_RELEASE(e->textureView, wgpuTextureViewRelease);
    }

    ecs_vec_fini_t(NULL, &f->subsets, box_gpu_layout_subset_t);
    ecs_os_free(f->entries);
    ecs_os_free(f);
}

void box_gpu_layout_group_remove(
    box_gpu_t *gpu,
    WGPUBindGroup group)
{
    box_gpu_layouts_t *l = gpu->layouts;
    box_gpu_layout_family_t *f = l && group ? ecs_map_get_deref(&l->families,
        box_gpu_layout_family_t, (uint64_t)(uintptr_t)group) : NULL;
    if (f) {
        ecs_map_remove(&l->families, (uint64_t)(uintptr_t)group);
        box_gpu_layout_family_free(f);
    }
}

WGPUBindGroup box_gpu_layout_group_create(
    box_gpu_t *gpu,
    const WGPUBindGroupDescriptor *desc)
{
    WGPUBindGroup result = wgpuDeviceCreateBindGroup(gpu->device, desc);
    box_gpu_layout_group_add(gpu, result, desc->layout, desc->entries,
        (int32_t)desc->entryCount);

    return result;
}

void box_gpu_layout_group_release(
    box_gpu_t *gpu,
    WGPUBindGroup *group)
{
    if (*group) {
        box_gpu_layout_group_remove(gpu, *group);
        wgpuBindGroupRelease(*group);
        *group = NULL;
    }
}

void box_gpu_layout_fini(
    box_gpu_t *gpu)
{
    box_gpu_layouts_t *l = gpu->layouts;
    int32_t i;
    if (!l) {
        goto done;
    }

    ecs_map_iter_t it = ecs_map_iter(&l->families);
    while (ecs_map_next(&it)) {
        box_gpu_layout_family_free(ecs_map_ptr(&it));
    }

    for (i = 0; i < ecs_vec_count(&l->reduced); i ++) {
        box_gpu_layout_reduced_t *r = *ecs_vec_get_t(&l->reduced, box_gpu_layout_reduced_t*, i);
        wgpuPipelineLayoutRelease(r->pipeline_layout);
        ecs_os_free(r);
    }

    for (i = 0; i < ecs_vec_count(&l->cuts); i ++) {
        wgpuBindGroupLayoutRelease(ecs_vec_get_t(&l->cuts, box_gpu_layout_cut_t, i)->layout);
    }

    for (i = 0; i < ecs_vec_count(&l->layouts); i ++) {
        box_gpu_layout_t *layout = *ecs_vec_get_t(&l->layouts, box_gpu_layout_t*, i);
        int32_t g;
        for (g = 0; g < layout->count; g ++) {
            wgpuBindGroupLayoutRelease(layout->groups[g]);
        }

        ecs_os_free(layout);
    }

    it = ecs_map_iter(&l->entries);
    while (ecs_map_next(&it)) {
        box_gpu_layout_entries_t *e = ecs_map_ptr(&it);
        ecs_os_free(e->entries);
        ecs_os_free(e);
    }

    ecs_map_fini(&l->families);
    ecs_map_fini(&l->pipelines);
    ecs_map_fini(&l->pipeline_layouts);
    ecs_map_fini(&l->entries);
    ecs_vec_fini_t(NULL, &l->reduced, box_gpu_layout_reduced_t*);
    ecs_vec_fini_t(NULL, &l->cuts, box_gpu_layout_cut_t);
    ecs_vec_fini_t(NULL, &l->layouts, box_gpu_layout_t*);
    if (box_gpu_binds.layouts == l) {
        ecs_os_memset_t(&box_gpu_binds, 0, box_gpu_binds_t);
    }

    ecs_os_free(l);
    gpu->layouts = NULL;
done:
    return;
}

/** Get the bind state of an encoder, taking the one used longest ago for an encoder without
 * one.
 *
 * @param encoder The encoder
 * @return The state
 */
static box_gpu_bind_state_t* box_gpu_bind_state(
    const void *encoder)
{
    box_gpu_binds_t *b = &box_gpu_binds;
    box_gpu_bind_state_t *result = &b->states[0];
    int32_t i;
    for (i = 0; i < BOX_GPU_BIND_ENCODERS; i ++) {
        box_gpu_bind_state_t *s = &b->states[i];
        if (s->encoder == encoder) {
            result = s;
            goto done;
        }

        if (s->used < result->used) {
            result = s;
        }
    }

    ecs_os_memset_t(result, 0, box_gpu_bind_state_t);
    result->encoder = encoder;
done:
    result->used = ++ b->clock;

    return result;
}

void box_gpu_layout_use(
    box_gpu_t *gpu)
{
    if (box_gpu_binds.layouts != gpu->layouts) {
        ecs_os_memset_t(&box_gpu_binds, 0, box_gpu_binds_t);
        box_gpu_binds.layouts = gpu->layouts;
    }
}

void box_gpu_bind_begin(
    const void *encoder)
{
    if (box_gpu_binds.layouts) {
        box_gpu_bind_state_t *s = box_gpu_bind_state(encoder);
        ecs_os_memset_t(s, 0, box_gpu_bind_state_t);
        s->encoder = encoder;
        s->used = box_gpu_binds.clock;
    }
}

/** Set a group of an encoder and count it.
 *
 * @param kind The kind of encoder
 * @param encoder The encoder
 * @param index Index of the group
 * @param group The group
 * @param count Dynamic offsets
 * @param offsets The dynamic offsets, NULL for none: webgpu.h takes no NULL for them
 */
static void box_gpu_bind_set(
    box_gpu_bind_kind_t kind,
    void *encoder,
    uint32_t index,
    WGPUBindGroup group,
    size_t count,
    const uint32_t *offsets)
{
    static const uint32_t none = 0;
    offsets = offsets ? offsets : &none;
    box_gpu_api.bind_groups ++;
    if (kind == BOX_GPU_BIND_RENDER) {
        wgpuRenderPassEncoderSetBindGroup(encoder, index, group, count, offsets);
    } else if (kind == BOX_GPU_BIND_BUNDLE) {
        wgpuRenderBundleEncoderSetBindGroup(encoder, index, group, count, offsets);
    } else {
        wgpuComputePassEncoderSetBindGroup(encoder, index, group, count, offsets);
    }
}

/** Get the group or subset of a group of a reducible layout that a pipeline binds.
 *
 * @param f The group
 * @param r Layout of the pipeline, NULL for a pipeline without a reduced layout
 * @param index Index of the group
 * @return The group or the subset
 */
static WGPUBindGroup box_gpu_bind_variant(
    box_gpu_layout_family_t *f,
    const box_gpu_layout_reduced_t *r,
    uint32_t index)
{
    box_gpu_layouts_t *l = box_gpu_binds.layouts;
    const box_gpu_layout_entries_t *e = NULL;
    WGPUBindGroupEntry entries[64];
    WGPUBindGroup result = f->group;
    int32_t i, count = 0;
    if (!r || (int32_t)index >= r->layout->count || r->layout->groups[index] != f->layout ||
        r->groups[index] == f->layout)
    {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&f->subsets); i ++) {
        const box_gpu_layout_subset_t *s = ecs_vec_get_t(
            &f->subsets, box_gpu_layout_subset_t, i);
        if (s->layout == r->groups[index]) {
            result = s->group;
            goto done;
        }
    }

    e = box_gpu_layout_entries(l, r->groups[index]);
    ecs_assert(f->count <= 64, ECS_INVALID_PARAMETER, NULL);
    for (i = 0; i < f->count; i ++) {
        if (e->bindings & (1ull << f->entries[i].binding)) {
            entries[count ++] = f->entries[i];
        }
    }

    result = wgpuDeviceCreateBindGroup(l->device, &(WGPUBindGroupDescriptor){
        .layout = r->groups[index],
        .entryCount = (size_t)count,
        .entries = entries
    });
    *ecs_vec_append_t(NULL, &f->subsets, box_gpu_layout_subset_t) = (box_gpu_layout_subset_t){
        .layout = r->groups[index],
        .group = result
    };
done:
    return result;
}

void box_gpu_bind_pipeline(
    box_gpu_bind_kind_t kind,
    void *encoder,
    void *pipeline)
{
    box_gpu_layouts_t *l = box_gpu_binds.layouts;
    box_gpu_bind_state_t *s;
    uint32_t i;
    box_gpu_api.pipelines ++;
    if (kind == BOX_GPU_BIND_RENDER) {
        wgpuRenderPassEncoderSetPipeline(encoder, pipeline);
    } else if (kind == BOX_GPU_BIND_BUNDLE) {
        wgpuRenderBundleEncoderSetPipeline(encoder, pipeline);
    } else {
        wgpuComputePassEncoderSetPipeline(encoder, pipeline);
    }

    if (!l) {
        goto done;
    }

    s = box_gpu_bind_state(encoder);
    s->reduced = ecs_map_get_deref(&l->pipelines, box_gpu_layout_reduced_t,
        (uint64_t)(uintptr_t)pipeline);
    for (i = 0; i < BOX_GPU_LAYOUT_GROUPS; i ++) {
        WGPUBindGroup group;
        if (!s->families[i]) {
            continue;
        }

        group = box_gpu_bind_variant(s->families[i], s->reduced, i);
        if (group != s->bound[i]) {
            box_gpu_bind_set(kind, encoder, i, group, s->counts[i], s->offsets[i]);
            s->bound[i] = group;
        }
    }

done:
    return;
}

void box_gpu_bind_group(
    box_gpu_bind_kind_t kind,
    void *encoder,
    uint32_t index,
    WGPUBindGroup group,
    size_t count,
    const uint32_t *offsets)
{
    box_gpu_layouts_t *l = box_gpu_binds.layouts;
    box_gpu_layout_family_t *f = NULL;
    box_gpu_bind_state_t *s;
    WGPUBindGroup bound = group;
    if (!l || index >= BOX_GPU_LAYOUT_GROUPS) {
        box_gpu_bind_set(kind, encoder, index, group, count, offsets);
        goto done;
    }

    s = box_gpu_bind_state(encoder);
    f = group ? ecs_map_get_deref(&l->families, box_gpu_layout_family_t,
        (uint64_t)(uintptr_t)group) : NULL;
    if (f) {
        ecs_assert(count <= BOX_GPU_LAYOUT_OFFSETS, ECS_INVALID_PARAMETER, NULL);
        bound = box_gpu_bind_variant(f, s->reduced, index);
        s->counts[index] = (uint32_t)count;
        if (count) {
            ecs_os_memcpy_n(s->offsets[index], offsets, uint32_t, (int32_t)count);
        }
    }

    s->families[index] = f;
    s->bound[index] = f ? bound : NULL;
    box_gpu_bind_set(kind, encoder, index, bound, count, offsets);
done:
    return;
}

#endif
