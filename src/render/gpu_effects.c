/**
 * @file render/gpu_effects.c
 * @brief Effect passes of the webgpu backend: HDR targets, the effect chain and its state.
 *
 * A view with effects renders into an HDR image; its effects run in order as fullscreen passes
 * between two HDR images and the last pass writes the target. State kept across frames, such
 * as an adapted exposure, is keyed by target, view and effect entity.
 *
 * The history of a bloom is a pair of history textures (gpu_history.c), which a reset of the
 * view invalidates.
 */

#include "gpu_effects.h"
#include "gpu_cull.h"
#include "gpu_fog_volume.h"
#include "gpu_history.h"
#include "gpu_texture.h"
#include "effects.h"
#include "packet_effect.h"
#include <math.h>

#ifdef BOX_RENDER_WGPU

/** Create a buffer that starts out zeroed.
 *
 * @param gpu The backend
 * @param size Bytes of the buffer
 * @param usage Usage of the buffer, besides copy destination
 * @return The buffer
 */
static WGPUBuffer box_gpu_fx_buffer(
    box_gpu_t *gpu,
    uint64_t size,
    WGPUBufferUsage usage)
{
    WGPUBufferDescriptor desc = { .usage = usage | WGPUBufferUsage_CopyDst, .size = size };

    return wgpuDeviceCreateBuffer(gpu->device, &desc);
}

WGPUTexture box_gpu_fx_texture(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height,
    WGPUTextureFormat format,
    uint32_t mips)
{
    WGPUTextureDescriptor desc = {
        .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
        .dimension = WGPUTextureDimension_2D,
        .size = { width ? width : 1, height ? height : 1, 1 },
        .format = format,
        .mipLevelCount = mips,
        .sampleCount = 1
    };

    return wgpuDeviceCreateTexture(gpu->device, &desc);
}

/** Create a texture with a mip chain in the HDR format that compute passes write.
 *
 * @param gpu The backend
 * @param width Width of the first mip, at least 1
 * @param height Height of the first mip, at least 1
 * @param mips Mip levels
 * @return The texture
 */
static WGPUTexture box_gpu_fx_chain_texture(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height,
    uint32_t mips)
{
    WGPUTextureDescriptor desc = {
        .usage = WGPUTextureUsage_StorageBinding | WGPUTextureUsage_TextureBinding,
        .dimension = WGPUTextureDimension_2D,
        .size = { width ? width : 1, height ? height : 1, 1 },
        .format = BOX_GPU_HDR_FORMAT,
        .mipLevelCount = mips,
        .sampleCount = 1
    };

    return wgpuDeviceCreateTexture(gpu->device, &desc);
}

/** Create the view of one mip level of a texture.
 *
 * @param texture The texture
 * @param level The mip level
 * @return The view
 */
static WGPUTextureView box_gpu_fx_level(
    WGPUTexture texture,
    uint32_t level)
{
    WGPUTextureViewDescriptor desc = {
        .format = wgpuTextureGetFormat(texture),
        .dimension = WGPUTextureViewDimension_2D,
        .baseMipLevel = level,
        .mipLevelCount = 1,
        .arrayLayerCount = 1,
        .aspect = WGPUTextureAspect_All
    };

    return wgpuTextureCreateView(texture, &desc);
}

/** Create a 3D texture that passes sample, filled with texels of 4 bytes.
 *
 * @param gpu The backend
 * @param size Texels along each edge
 * @param format Color format, of 4 bytes per texel
 * @param texels The texels, x fastest, then y, then z
 * @param view Receives the view of the texture
 * @return The texture
 */
static WGPUTexture box_gpu_fx_volume(
    box_gpu_t *gpu,
    uint32_t size,
    WGPUTextureFormat format,
    const uint32_t *texels,
    WGPUTextureView *view)
{
    WGPUTextureDescriptor desc = {
        .usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst,
        .dimension = WGPUTextureDimension_3D,
        .size = { size, size, size },
        .format = format,
        .mipLevelCount = 1,
        .sampleCount = 1
    };
    WGPUTexture result = wgpuDeviceCreateTexture(gpu->device, &desc);
    WGPUTexelCopyTextureInfo dst = { .texture = result, .aspect = WGPUTextureAspect_All };
    WGPUTexelCopyBufferLayout layout = { .bytesPerRow = size * 4, .rowsPerImage = size };
    WGPUExtent3D extent = { size, size, size };
    WGPUTextureViewDescriptor view_desc = {
        .format = format,
        .dimension = WGPUTextureViewDimension_3D,
        .mipLevelCount = 1,
        .arrayLayerCount = 1,
        .aspect = WGPUTextureAspect_All
    };
    box_gpu_queue_write_texture(gpu->queue, &dst, texels, (size_t)size * size * size * 4, &layout,
        &extent);
    *view = wgpuTextureCreateView(result, &view_desc);

    return result;
}

/** Get the view of the Tony McMapface LUT, loaded from its file on first use.
 *
 * @param gpu The backend
 * @return The view, NULL when the file cannot be loaded
 */
static WGPUTextureView box_gpu_fx_tony(
    box_gpu_t *gpu)
{
    box_gpu_effects_t *fx = gpu->effects;
    char *error = NULL;
    uint32_t *texels = NULL;
    if (fx->tony_view || fx->tony_failed) {
        goto done;
    }

    texels = box_render_tony_load(BOX_RENDER_TONY_PATH, &error);
    if (!texels) {
        ecs_err("tonemap: %s", error);
        ecs_os_free(error);
        fx->tony_failed = true;
        goto done;
    }

    fx->tony = box_gpu_fx_volume(gpu, BOX_RENDER_TONY_SIZE, BOX_GPU_TONY_FORMAT, texels,
        &fx->tony_view);
    ecs_os_free(texels);
done:
    return fx->tony_view;
}

/** Create the bind group and pipeline layout of the passes of an effect shader: the input image,
 * the sampler and the uniforms, the bindings its passes fill from their chain, then its own.
 *
 * @param gpu The backend
 * @param l Receives the layouts
 * @param shader Shader handle
 * @param bindings BOX_GPU_FX_DEPTH, BOX_GPU_FX_AUX and BOX_GPU_FX_VIEW
 * @param uniform_stages Stages that read the uniforms
 * @param own The bindings its passes pass themselves (box_gpu_fx_pass_t.entries)
 * @param own_count Bindings in own
 */
static void box_gpu_fx_layout_init(
    box_gpu_t *gpu,
    box_gpu_fx_layout_t *l,
    uint32_t shader,
    uint32_t bindings,
    WGPUShaderStage uniform_stages,
    const WGPUBindGroupLayoutEntry *own,
    uint32_t own_count)
{
    WGPUShaderStage frag = WGPUShaderStage_Fragment;
    WGPUBindGroupLayoutEntry entries[8] = {
        box_gpu_entry_texture(0, frag, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D),
        box_gpu_entry_sampler(1, frag, WGPUSamplerBindingType_Filtering),
        box_gpu_entry_uniform(2, uniform_stages, 0)
    };
    uint32_t count = 3, i;
    if (bindings & BOX_GPU_FX_DEPTH) {
        entries[count ++] = box_gpu_entry_texture(3, frag, WGPUTextureSampleType_Depth,
            WGPUTextureViewDimension_2D);
    }

    if (bindings & BOX_GPU_FX_AUX) {
        entries[count ++] = box_gpu_entry_texture(4, frag, WGPUTextureSampleType_Float,
            WGPUTextureViewDimension_2D);
    }

    if (bindings & BOX_GPU_FX_VIEW) {
        entries[count ++] = box_gpu_entry_uniform(7, frag, sizeof(box_gpu_view_uniforms_t));
    }

    ecs_assert(count + own_count <= 8, ECS_INTERNAL_ERROR, NULL);
    for (i = 0; i < own_count; i ++) {
        entries[count ++] = own[i];
    }

    l->shader = shader;
    l->bindings = bindings;
    l->layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = count, .entries = entries });
    l->pipeline_layout = box_gpu_pipeline_layout1(gpu, l->layout);
}

/** Get the bindings of the passes of an effect shader.
 *
 * @param fx The effects
 * @param shader Shader handle
 * @return The layouts
 */
static const box_gpu_fx_layout_t* box_gpu_fx_layout(
    const box_gpu_effects_t *fx,
    uint32_t shader)
{
    const box_gpu_fx_layout_t *result = NULL;
    int32_t i;
    for (i = 0; !result && i < BOX_GPU_FX_LAYOUTS; i ++) {
        result = fx->layouts[i].shader == shader ? &fx->layouts[i] : NULL;
    }

    ecs_assert(result != NULL, ECS_INTERNAL_ERROR, "effect shader without a layout");

    return result;
}

void box_gpu_effects_init(
    box_gpu_t *gpu)
{
    box_gpu_effects_t *fx = ecs_os_calloc_t(box_gpu_effects_t);
    WGPUShaderStage frag = WGPUShaderStage_Fragment;
    WGPUBindGroupLayoutEntry tonemap[2] = {
        box_gpu_entry_readonly(5, frag, 0),
        box_gpu_entry_texture(6, frag, WGPUTextureSampleType_Float, WGPUTextureViewDimension_3D)
    };
    WGPUBindGroupLayoutEntry smaa[4] = {
        box_gpu_entry_texture(3, frag, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D),
        box_gpu_entry_texture(4, frag, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D),
        box_gpu_entry_texture(5, frag, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D),
        box_gpu_entry_texture(6, frag, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D)
    };
    box_gpu_fx_layout_t *l = fx->layouts;
    WGPUShaderStage comp = WGPUShaderStage_Compute;
    WGPUBindGroupLayoutEntry measure[4] = {
        box_gpu_entry_texture(0, comp, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D),
        box_gpu_entry_storage(1, comp),
        box_gpu_entry_storage(2, comp),
        box_gpu_entry_uniform(3, comp, 0)
    };
    WGPUBindGroupLayoutEntry bloom[6] = {
        box_gpu_entry_texture(0, comp, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D),
        box_gpu_entry_sampler(1, comp, WGPUSamplerBindingType_Filtering),
        box_gpu_entry_uniform(2, comp, 0),
        box_gpu_entry_texture(4, comp, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D),
        box_gpu_entry_storage_texture(5, comp, WGPUStorageTextureAccess_WriteOnly,
            BOX_GPU_HDR_FORMAT, WGPUTextureViewDimension_2D),
        box_gpu_entry_uniform(6, comp, 0)
    };
    float unit[4] = { 0.0f, 1.0f, 0.0f, 0.0f };
    box_gpu_fx_layout_init(gpu, l ++, BOX_RENDER_SHADER_TONEMAP, BOX_GPU_FX_AUX, frag,
        tonemap, 2);
    box_gpu_fx_layout_init(gpu, l ++, BOX_RENDER_SHADER_GRADING, BOX_GPU_FX_AUX, frag, NULL, 0);
    box_gpu_fx_layout_init(gpu, l ++, BOX_RENDER_SHADER_VIGNETTE, 0, frag, NULL, 0);
    box_gpu_fx_layout_init(gpu, l ++, BOX_RENDER_SHADER_FXAA, 0, frag, NULL, 0);
    box_gpu_fx_layout_init(gpu, l ++, BOX_RENDER_SHADER_CHROMATIC_ABERRATION, 0, frag, NULL, 0);
    box_gpu_fx_layout_init(gpu, l ++, BOX_RENDER_SHADER_DEPTH_OF_FIELD,
        BOX_GPU_FX_DEPTH | BOX_GPU_FX_AUX, frag, NULL, 0);
    box_gpu_fx_layout_init(gpu, l ++, BOX_RENDER_SHADER_FOG,
        BOX_GPU_FX_DEPTH | BOX_GPU_FX_AUX | BOX_GPU_FX_VIEW, frag, NULL, 0);
    box_gpu_fx_layout_init(gpu, l ++, BOX_RENDER_SHADER_BLOOM, BOX_GPU_FX_AUX, frag, NULL, 0);
    box_gpu_fx_layout_init(gpu, l ++, BOX_RENDER_SHADER_SMAA, 0, frag | WGPUShaderStage_Vertex,
        smaa, 4);
    ecs_assert(l == fx->layouts + BOX_GPU_FX_LAYOUTS, ECS_INTERNAL_ERROR, NULL);
    fx->measure_layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 4, .entries = measure });
    fx->measure_pipeline_layout = box_gpu_pipeline_layout1(gpu, fx->measure_layout);
    fx->bloom_layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 6, .entries = bloom });
    fx->bloom_pipeline_layout = box_gpu_pipeline_layout1(gpu, fx->bloom_layout);
    fx->placeholder_view = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = BOX_GPU_HDR_FORMAT
    });
    fx->placeholder_3d_view = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = BOX_GPU_TONY_FORMAT,
        .dimension = WGPUTextureViewDimension_3D
    });
    fx->unit_exposure = box_gpu_fx_buffer(gpu, sizeof(unit), WGPUBufferUsage_Storage);
    box_gpu_queue_write_buffer(gpu->queue, fx->unit_exposure, 0, unit, sizeof(unit));
    ecs_vec_init_t(NULL, &fx->pipelines, box_gpu_fx_pipeline_t, 0);
    gpu->effects = fx;
}

/** Release the mip chain and the prefilter levels of a bloom.
 *
 * @param s The state
 */
static void box_gpu_fx_mips_free(
    box_gpu_fx_state_t *s)
{
    int32_t i;
    box_gpu_groups_fini(&s->groups);
    for (i = 0; i < s->mip_count; i ++) {
        wgpuTextureViewRelease(s->mips[i]);
        s->mips[i] = NULL;
    }

    BOX_GPU_RELEASE(s->bloom, wgpuTextureRelease);

    for (i = 0; i < s->prefilter_count; i ++) {
        wgpuTextureViewRelease(s->prefilter_mips[i]);
        s->prefilter_mips[i] = NULL;
    }

    BOX_GPU_RELEASE(s->prefilter, wgpuTextureRelease);

    for (i = 0; i < s->mip_count - 1; i ++) {
        wgpuTextureViewRelease(s->up_mips[i]);
        s->up_mips[i] = NULL;
    }

    BOX_GPU_RELEASE(s->up, wgpuTextureRelease);

    s->mip_count = 0;
    s->prefilter_count = 0;
    s->width = 0;
    s->height = 0;
    s->render_width = 0;
    s->render_height = 0;
}

/** Release the state of an effect and everything it owns.
 *
 * @param s The state
 */
static void box_gpu_fx_state_free(
    box_gpu_fx_state_t *s)
{
    box_gpu_fx_mips_free(s);
    BOX_GPU_RELEASE(s->uniforms, wgpuBufferRelease);
    BOX_GPU_RELEASE(s->histogram, wgpuBufferRelease);
    BOX_GPU_RELEASE(s->exposure, wgpuBufferRelease);
    BOX_GPU_RELEASE(s->steps, wgpuBufferRelease);

    ecs_os_free(s);
}

void box_gpu_fx_states_purge(
    box_gpu_t *gpu,
    box_gpu_view_state_t *s,
    bool all)
{
    int32_t i;
    for (i = ecs_vec_count(&s->effects) - 1; i >= 0; i --) {
        box_gpu_fx_state_t *fs = *ecs_vec_get_t(&s->effects, box_gpu_fx_state_t*, i);
        if (all || gpu->cull->frame - fs->frame > BOX_GPU_FX_IDLE) {
            box_gpu_fx_state_free(fs);
            ecs_vec_remove_t(&s->effects, box_gpu_fx_state_t*, i);
        }
    }

    if (all) {
        ecs_vec_fini_t(NULL, &s->effects, box_gpu_fx_state_t*);
    }
}

void box_gpu_fx_target_purge(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    bool all)
{
    box_gpu_fx_target_t *ft = t->effects;
    if (!ft || (!all && gpu->cull->frame - ft->frame <= BOX_GPU_FX_IDLE)) {
        goto done;
    }

    box_gpu_texture_release(&ft->hdr[0], &ft->hdr_views[0]);
    box_gpu_texture_release(&ft->hdr[1], &ft->hdr_views[1]);
    box_gpu_texture_release(&ft->smaa_edges, &ft->smaa_edges_view);
    box_gpu_texture_release(&ft->smaa_weights, &ft->smaa_weights_view);
    box_gpu_fx_dof_release(ft);
    box_gpu_groups_fini(&ft->groups);
    ecs_os_free(ft);
    t->effects = NULL;
done:
    return;
}

/** Release the effect pipelines.
 *
 * @param fx The effects
 */
static void box_gpu_fx_pipelines_free(
    box_gpu_effects_t *fx)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&fx->pipelines); i ++) {
        box_gpu_fx_pipeline_t *p = ecs_vec_get_t(&fx->pipelines, box_gpu_fx_pipeline_t, i);
        box_gpu_render_stage_release(&p->stage);
    }

    ecs_vec_clear(&fx->pipelines);
    box_gpu_compute_set_release(&fx->measure);
    box_gpu_compute_set_release(&fx->bloom);
}

void box_gpu_effects_fini(
    box_gpu_t *gpu)
{
    box_gpu_effects_t *fx = gpu->effects;
    int32_t i;
    if (!fx) {
        goto done;
    }

    box_gpu_fx_pipelines_free(fx);
    ecs_vec_fini_t(NULL, &fx->pipelines, box_gpu_fx_pipeline_t);
    box_gpu_texture_release(&fx->tony, &fx->tony_view);
    box_gpu_texture_release(&fx->smaa_area, &fx->smaa_area_view);
    box_gpu_texture_release(&fx->smaa_search, &fx->smaa_search_view);
    wgpuBufferRelease(fx->unit_exposure);
    wgpuPipelineLayoutRelease(fx->measure_pipeline_layout);
    wgpuBindGroupLayoutRelease(fx->measure_layout);
    wgpuPipelineLayoutRelease(fx->bloom_pipeline_layout);
    wgpuBindGroupLayoutRelease(fx->bloom_layout);
    for (i = 0; i < BOX_GPU_FX_LAYOUTS; i ++) {
        wgpuPipelineLayoutRelease(fx->layouts[i].pipeline_layout);
        wgpuBindGroupLayoutRelease(fx->layouts[i].layout);
    }

    ecs_os_free(fx);
    gpu->effects = NULL;
done:
    return;
}

/** Add the output times the blend constant to the color and keep the alpha */
static const WGPUBlendState box_gpu_fx_blend_add = {
    .color = {
        .operation = WGPUBlendOperation_Add,
        .srcFactor = WGPUBlendFactor_Constant,
        .dstFactor = WGPUBlendFactor_One
    },
    .alpha = {
        .operation = WGPUBlendOperation_Add,
        .srcFactor = WGPUBlendFactor_Zero,
        .dstFactor = WGPUBlendFactor_One
    }
};

/** Get the pipeline of an effect entry point, created on first use and again when its shader
 * was recompiled, keeping the previous one until then, with the layout of its shader.
 *
 * @param gpu The backend
 * @param pass The pass
 * @return The pipeline, NULL while the shader has no module
 */
static WGPURenderPipeline box_gpu_fx_pipeline(
    box_gpu_t *gpu,
    const box_gpu_fx_pass_t *pass)
{
    box_gpu_effects_t *fx = gpu->effects;
    box_gpu_fx_pipeline_t *found = NULL;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&fx->pipelines); i ++) {
        box_gpu_fx_pipeline_t *p = ecs_vec_get_t(&fx->pipelines, box_gpu_fx_pipeline_t, i);
        if (p->shader == pass->shader && p->format == pass->format &&
            p->blend == pass->blend && !strcmp(p->entry, pass->entry))
        {
            found = p;
            break;
        }
    }

    if (!found) {
        found = ecs_vec_append_t(NULL, &fx->pipelines, box_gpu_fx_pipeline_t);
        ecs_os_memset_t(found, 0, box_gpu_fx_pipeline_t);
        found->shader = pass->shader;
        found->entry = pass->entry;
        found->format = pass->format;
        found->blend = pass->blend;
    }

    return box_gpu_render_stage(gpu, &found->stage, &(box_gpu_pass_desc_t){
        .shader = pass->shader,
        .layout = box_gpu_fx_layout(fx, pass->shader)->pipeline_layout,
        .vertex = pass->vertex,
        .fragment = pass->entry,
        .format = pass->format,
        .blend = pass->blend == BOX_GPU_FX_OVER ? &box_gpu_blend_over
            : pass->blend == BOX_GPU_FX_ADD ? &box_gpu_fx_blend_add : NULL
    });
}

/** Record a fullscreen pass with its pipeline and bind group.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param pass The pass
 * @param pipeline The pipeline of the pass
 * @param group The bind group of the pass
 */
static void box_gpu_fx_record(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_gpu_fx_pass_t *pass,
    WGPURenderPipeline pipeline,
    WGPUBindGroup group)
{
    WGPUColor constant = { pass->constant, pass->constant, pass->constant, pass->constant };
    box_gpu_fullscreen_pass(gpu, ctx->encoder, &(box_gpu_fullscreen_t){
        .view = pass->output,
        .load = pass->blend == BOX_GPU_FX_REPLACE ? WGPULoadOp_Clear : WGPULoadOp_Load,
        .pipeline = pipeline,
        .group = group,
        .constant = pass->blend == BOX_GPU_FX_ADD ? &constant : NULL,
        .label = box_gpu_shader_label(gpu, box_gpu_shader_get(gpu, pass->shader))
    });
}

bool box_gpu_fx_draw(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_gpu_fx_pass_t *pass)
{
    box_gpu_effects_t *fx = gpu->effects;
    const box_gpu_fx_layout_t *l = box_gpu_fx_layout(fx, pass->shader);
    WGPURenderPipeline pipeline = box_gpu_fx_pipeline(gpu, pass);
    uint32_t count = 3, i;
    if (!pipeline) {
        goto done;
    }

    WGPUBindGroupEntry entries[8] = {
        { .binding = 0, .textureView = pass->input },
        { .binding = 1, .sampler = gpu->sampler },
        { .binding = 2, .buffer = pass->uniforms, .size = BOX_GPU_FX_UNIFORMS }
    };
    if (l->bindings & BOX_GPU_FX_DEPTH) {
        entries[count ++] = (WGPUBindGroupEntry){
            .binding = 3, .textureView = ctx->t->depth_view
        };
    }

    if (l->bindings & BOX_GPU_FX_AUX) {
        entries[count ++] = (WGPUBindGroupEntry){
            .binding = 4, .textureView = pass->aux ? pass->aux : fx->placeholder_view
        };
    }

    if (l->bindings & BOX_GPU_FX_VIEW) {
        entries[count ++] = (WGPUBindGroupEntry){
            .binding = 7,
            .buffer = gpu->view_buffer,
            .offset = ctx->view_offset,
            .size = sizeof(box_gpu_view_uniforms_t)
        };
    }

    ecs_assert(count + pass->entry_count <= 8, ECS_INTERNAL_ERROR, NULL);
    for (i = 0; i < pass->entry_count; i ++) {
        entries[count ++] = pass->entries[i];
    }

    WGPUBindGroup group = box_gpu_group_find(gpu, &ctx->ft->groups, ctx->packet->frame,
        l->layout, entries, count);
    box_gpu_fx_record(gpu, ctx, pass, pipeline, group);
done:
    return pipeline != NULL;
}

box_gpu_fx_state_t* box_gpu_fx_state(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    ecs_entity_t effect,
    int32_t kind)
{
    ecs_vec_t *states = &ctx->state->effects;
    box_gpu_fx_state_t *result = NULL;
    int32_t i;
    for (i = 0; i < ecs_vec_count(states); i ++) {
        box_gpu_fx_state_t *s = *ecs_vec_get_t(states, box_gpu_fx_state_t*, i);
        if (s->effect == effect && s->kind == kind) {
            result = s;
            break;
        }
    }

    if (!result) {
        result = ecs_os_calloc_t(box_gpu_fx_state_t);
        ecs_vec_init_t(NULL, &result->groups, box_gpu_cached_group_t, 0);
        result->effect = effect;
        result->kind = kind;
        result->uniforms = box_gpu_fx_buffer(gpu, BOX_GPU_FX_UNIFORMS, WGPUBufferUsage_Uniform);
        *ecs_vec_append_t(NULL, states, box_gpu_fx_state_t*) = result;
    }

    if (result->frame != ctx->packet->frame) {
        box_gpu_groups_sweep(&result->groups, result->frame);
        result->frame = ctx->packet->frame;
    }

    return result;
}

void box_gpu_fx_uniforms(
    box_gpu_t *gpu,
    box_gpu_fx_state_t *s,
    const void *data,
    size_t size)
{
    box_gpu_queue_write_buffer(gpu->queue, s->uniforms, 0, data, size);
}

/** Get the exposure compute pipelines, created again when the exposure shader was recompiled;
 * the previous ones stay until both new ones exist.
 *
 * @param gpu The backend
 * @return Whether both pipelines exist
 */
static bool box_gpu_fx_measure_pipelines(
    box_gpu_t *gpu)
{
    box_gpu_effects_t *fx = gpu->effects;
    box_gpu_compute_entry_t entries[2] = {
        { fx->measure_pipeline_layout, "histogram_main" },
        { fx->measure_pipeline_layout, "adapt_main" }
    };

    return box_gpu_compute_set_update(gpu, &fx->measure, BOX_RENDER_SHADER_EXPOSURE, entries, 2);
}

/** Fill the uniforms of the exposure passes from resolved settings.
 *
 * @param a The settings
 * @param delta Seconds the frame advanced
 * @param out Receives the uniforms
 */
static void box_gpu_fx_measure_settings(
    const AutoExposure *a,
    float delta,
    box_gpu_measure_uniforms_t *out)
{
    ecs_os_memset_t(out, 0, box_gpu_measure_uniforms_t);
    out->range[0] = a->min_log_luma;
    out->range[1] = a->max_log_luma - a->min_log_luma;
    out->range[2] = a->low_percentile;
    out->range[3] = a->high_percentile;
    out->adapt[0] = a->speed_up;
    out->adapt[1] = a->speed_down;
    out->adapt[2] = log2f(a->min_brightness);
    out->adapt[3] = log2f(a->max_brightness);
    out->target[0] = a->target_brightness > 0 ? log2f(a->target_brightness) : 0.0f;
    out->target[1] = a->exposure_compensation;
    out->target[2] = a->min_exposure > 0 ? log2f(a->min_exposure) : -BOX_GPU_EXPOSURE_LIMIT;
    out->target[3] = a->max_exposure > 0 ? log2f(a->max_exposure) : BOX_GPU_EXPOSURE_LIMIT;
    out->target[3] = glm_max(out->target[3], out->target[2]);
    out->frame[0] = glm_max(delta, 0.0f);
    out->frame[1] = a->target_brightness > 0 ? 1.0f : 0.0f;
}

/** Measure the brightness of the image and adapt the exposure of an effect.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param e The effect pass, with an exposure
 * @return The buffer of the adapted exposure, NULL when the exposure shader has no module
 */
static WGPUBuffer box_gpu_fx_measure(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e)
{
    box_gpu_effects_t *fx = gpu->effects;
    box_gpu_measure_uniforms_t u;
    WGPUBuffer result = NULL;
    if (!box_gpu_fx_measure_pipelines(gpu)) {
        goto done;
    }

    box_gpu_fx_state_t *s = box_gpu_fx_state(gpu, ctx, e->exposure, BOX_GPU_FX_MEASURE);
    if (!s->histogram) {
        s->histogram = box_gpu_fx_buffer(gpu,
            BOX_GPU_EXPOSURE_BINS * sizeof(uint32_t), WGPUBufferUsage_Storage);
        s->exposure = box_gpu_fx_buffer(gpu, 4 * sizeof(float), WGPUBufferUsage_Storage);
    }

    uint32_t w = (uint32_t)ctx->ft->width, h = (uint32_t)ctx->ft->height, stride = 1;
    while ((uint64_t)(w / stride) * (h / stride) > BOX_GPU_EXPOSURE_SAMPLES) {
        stride *= 2;
    }

    box_gpu_fx_measure_settings(&e->auto_exposure, ctx->packet->delta, &u);
    u.frame[2] = (float)stride;
    box_gpu_fx_uniforms(gpu, s, &u, sizeof(u));
    WGPUBindGroupEntry entries[4] = {
        { .binding = 0, .textureView = ctx->input },
        { .binding = 1, .buffer = s->histogram,
            .size = BOX_GPU_EXPOSURE_BINS * sizeof(uint32_t) },
        { .binding = 2, .buffer = s->exposure, .size = 4 * sizeof(float) },
        { .binding = 3, .buffer = s->uniforms, .size = BOX_GPU_FX_UNIFORMS }
    };
    WGPUBindGroup group = box_gpu_group_find(gpu, &ctx->ft->groups, ctx->packet->frame,
        fx->measure_layout, entries, 4);
    w = (w + stride - 1) / stride;
    h = (h + stride - 1) / stride;
    WGPUComputePassEncoder cp = box_gpu_compute_pass(gpu, ctx->encoder, NULL, "auto exposure");
    box_gpu_compute_bind_group(cp, 0, group, 0, NULL);
    box_gpu_compute_bind_pipeline(cp, box_gpu_compute_set_pipeline(&fx->measure, 0));
    box_gpu_compute_dispatch(cp,
        (w + BOX_GPU_EXPOSURE_GROUP - 1) / BOX_GPU_EXPOSURE_GROUP,
        (h + BOX_GPU_EXPOSURE_GROUP - 1) / BOX_GPU_EXPOSURE_GROUP, 1);
    box_gpu_compute_bind_pipeline(cp, box_gpu_compute_set_pipeline(&fx->measure, 1));
    box_gpu_compute_dispatch(cp, 1, 1, 1);
    box_gpu_compute_pass_end(cp);
    result = s->exposure;
done:
    return result;
}

/** Fill the uniforms of the color grading of a pass.
 *
 * @param gpu The backend
 * @param e The pass
 * @param u Receives the uniforms
 * @return The view of its LUT, NULL without one
 */
static WGPUTextureView box_gpu_fx_grading_fill(
    box_gpu_t *gpu,
    const box_render_effect_t *e,
    box_gpu_grading_uniforms_t *u)
{
    const box_render_grading_t *g = &e->grading;
    const ColorGrading *c = &g->settings;
    WGPUTextureView lut = g->lut && g->lut_size > 1 ? box_gpu_texture_cookie(gpu, g->lut) : NULL;
    float balance[3][3];
    bool curve = false;
    int32_t i, j;
    ecs_os_memset_t(u, 0, box_gpu_grading_uniforms_t);
    box_render_grading_balance(c, balance);
    for (i = 0; i < 3; i ++) {
        for (j = 0; j < 3; j ++) {
            u->balance[i][j] = balance[i][j];
        }

        u->lift[i] = c->lift[i];
        u->gain[i] = c->gain[i];
        u->inv_gamma[i] = 1.0f / c->gamma[i];
        curve = curve || c->lift[i] != 0.0f || c->gamma[i] != 1.0f;
    }

    u->params[0] = c->contrast;
    u->params[1] = c->saturation;
    u->params[2] = c->vibrance;
    u->params[3] = g->display ? 1.0f : 0.0f;
    u->lift[3] = c->lut_strength;
    u->gain[3] = lut ? (float)g->lut_size : 0.0f;
    u->inv_gamma[3] = curve ? 1.0f : 0.0f;

    return lut;
}

/** Fill the uniforms of the vignette of a pass.
 *
 * @param ctx The chain
 * @param e The pass
 * @param u Receives the uniforms
 */
static void box_gpu_fx_vignette_fill(
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e,
    box_gpu_vignette_uniforms_t *u)
{
    const Vignette *v = &e->vignette;
    ecs_os_memset_t(u, 0, box_gpu_vignette_uniforms_t);
    u->params[0] = v->intensity;
    u->params[1] = v->radius;
    u->params[2] = v->smoothness;
    u->params[3] = v->roundness;
    u->shape[0] = v->center[0];
    u->shape[1] = v->center[1];
    u->shape[2] = ctx->ft->height > 0 ? (float)ctx->ft->width / (float)ctx->ft->height : 1.0f;
    u->color[0] = box_srgb8_to_linear(v->color.r);
    u->color[1] = box_srgb8_to_linear(v->color.g);
    u->color[2] = box_srgb8_to_linear(v->color.b);
}

/** Record a tone map or exposure pass, or a copy of the image when the pass is NULL.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param e The pass, NULL to copy the image
 * @param grading The color grading pass it applies after the tone map, NULL for none
 * @param vignette The vignette pass it applies last, NULL for none
 * @return Whether the pass was recorded
 */
static bool box_gpu_fx_tonemap(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e,
    const box_render_effect_t *grading,
    const box_render_effect_t *vignette)
{
    box_gpu_tonemap_uniforms_t u;
    WGPUBuffer exposure = e && e->exposure ? box_gpu_fx_measure(gpu, ctx, e) : NULL;
    WGPUTextureView lut = NULL, grading_lut = NULL;
    ecs_os_memset_t(&u, 0, box_gpu_tonemap_uniforms_t);
    if (grading) {
        grading_lut = box_gpu_fx_grading_fill(gpu, grading, &u.grading);
        u.flags[2] |= BOX_GPU_TONEMAP_GRADING;
    }

    if (vignette) {
        box_gpu_fx_vignette_fill(ctx, vignette, &u.vignette);
        u.flags[2] |= BOX_GPU_TONEMAP_VIGNETTE;
    }

    box_gpu_fx_state_t *s = box_gpu_fx_state(gpu, ctx, e ? e->entity : 0,
        e ? (int32_t)e->kind : BOX_GPU_FX_COPY);
    u.flags[0] = exposure ? 1u : 0u;
    if (e && e->kind == BOX_RENDER_EFFECT_TONEMAP) {
        u.flags[1] = 1u;
        if (e->tonemap == TonemapOperatorTonyMcMapface) {
            lut = box_gpu_fx_tony(gpu);
            u.flags[1] = lut ? 2u : 1u;
        }
    }

    box_gpu_fx_uniforms(gpu, s, &u, sizeof(u));
    WGPUBindGroupEntry entries[2] = {
        {
            .binding = 5,
            .buffer = exposure ? exposure : gpu->effects->unit_exposure,
            .size = 4 * sizeof(float)
        },
        { .binding = 6, .textureView = lut ? lut : gpu->effects->placeholder_3d_view }
    };

    return box_gpu_fx_draw(gpu, ctx, &(box_gpu_fx_pass_t){
        .shader = BOX_RENDER_SHADER_TONEMAP,
        .entry = "fs",
        .input = ctx->input,
        .aux = grading_lut,
        .uniforms = s->uniforms,
        .entries = entries,
        .entry_count = 2,
        .output = ctx->output,
        .format = ctx->format,
        .blend = ctx->blend
    });
}

/** Get the blend of a bloom mip into the mip above it, following the boost of the wide mips
 * and the high pass.
 *
 * @param b The settings
 * @param mip The mip
 * @param max_mip The last mip
 * @return The blend
 */
static float box_gpu_fx_bloom_blend(
    const Bloom *b,
    float mip,
    float max_mip)
{
    float result = b->intensity;
    if (max_mip <= 0) {
        goto done;
    }

    float t = mip / max_mip;
    float curve = 1.0f / (1.0f - b->low_frequency_boost_curvature);
    float boost = (1.0f - powf(1.0f - t, curve)) * b->low_frequency_boost;
    float high_pass = 1.0f - glm_clamp(
        (t - b->high_pass_frequency) / b->high_pass_frequency, 0.0f, 1.0f);
    boost *= 1.0f - b->intensity;
    result = (b->intensity + boost) * high_pass;
done:
    return result;
}

/** Make the mip chain of a bloom match the render size and its settings.
 *
 * The first mip is half the render size, or smaller when max_mip_dimension limits it.
 *
 * A smaller first mip gets prefilter levels, the halvings of the image down to the last one
 * at most twice the first mip, so no filter shrinks its input more than twice.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param s The state
 * @param b The settings
 */
static void box_gpu_fx_bloom_mips(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    box_gpu_fx_state_t *s,
    const Bloom *b)
{
    uint32_t rw = (uint32_t)ctx->ft->width, rh = (uint32_t)ctx->ft->height;
    uint32_t longer = rw > rh ? rw : rh;
    uint32_t limit = (uint32_t)b->max_mip_dimension;
    uint32_t hw = rw >> 1 ? rw >> 1 : 1, hh = rh >> 1 ? rh >> 1 : 1;
    uint32_t w = hw, h = hh, shorter, level, count = 1, levels = 0, i;
    if (longer / 2 > limit) {
        w = (uint32_t)(((uint64_t)rw * limit + longer / 2) / longer);
        h = (uint32_t)(((uint64_t)rh * limit + longer / 2) / longer);
        w = w ? w : 1;
        h = h ? h : 1;
    }

    if (s->bloom && s->width == w && s->height == h &&
        s->render_width == rw && s->render_height == rh)
    {
        goto done;
    }

    box_gpu_fx_mips_free(s);
    if (w != hw || h != hh) {
        uint32_t edge = w > h ? w : h;
        level = hw > hh ? hw : hh;
        levels = 1;
        while (level > edge * 2 && levels < BOX_GPU_BLOOM_PREFILTER) {
            levels ++;
            level >>= 1;
        }

        s->prefilter = box_gpu_fx_chain_texture(gpu, hw, hh, levels);
        for (i = 0; i < levels; i ++) {
            s->prefilter_mips[i] = box_gpu_fx_level(s->prefilter, i);
        }
    }

    shorter = w < h ? w : h;
    while (shorter >= BOX_GPU_BLOOM_LEAF * 2 && count < BOX_GPU_BLOOM_MIPS) {
        count ++;
        shorter >>= 1;
    }

    s->bloom = box_gpu_fx_chain_texture(gpu, w, h, count);
    for (i = 0; i < count; i ++) {
        s->mips[i] = box_gpu_fx_level(s->bloom, i);
    }

    if (count > 1) {
        s->up = box_gpu_fx_chain_texture(gpu, w, h, count - 1);
        for (i = 0; i < count - 1; i ++) {
            s->up_mips[i] = box_gpu_fx_level(s->up, i);
        }
    }

    s->mip_count = (int32_t)count;
    s->prefilter_count = (int32_t)levels;
    s->width = w;
    s->height = h;
    s->render_width = rw;
    s->render_height = rh;
done:
    return;
}

/** Fill the uniforms of the bloom passes.
 *
 * @param s The state, with its mip chain
 * @param b The settings
 * @param history Whether the history of the first mip holds the previous frame
 * @param out Receives the uniforms
 */
static void box_gpu_fx_bloom_settings(
    const box_gpu_fx_state_t *s,
    const Bloom *b,
    bool history,
    box_gpu_bloom_uniforms_t *out)
{
    float knee = b->threshold * b->threshold_softness;
    ecs_os_memset_t(out, 0, box_gpu_bloom_uniforms_t);
    out->threshold[0] = b->threshold;
    out->threshold[1] = b->threshold - knee;
    out->threshold[2] = 2.0f * knee;
    out->threshold[3] = 0.25f / (knee + 1e-5f);
    out->params[0] = b->firefly_clamp;
    out->params[1] = box_gpu_fx_bloom_blend(b, 0, (float)(s->mip_count - 1));
    out->params[2] = history ? b->temporal : 0.0f;
    out->first[0] = 1.0f / (float)s->width;
    out->first[1] = 1.0f / (float)s->height;
}

/** Describe the history of the first mip of a bloom.
 *
 * @param ctx The chain
 * @param e The pass
 * @param s The state, with its mip chain
 * @param out Receives the key and shape of the history pair
 */
static void box_gpu_fx_bloom_history_desc(
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e,
    const box_gpu_fx_state_t *s,
    box_gpu_history_desc_t *out)
{
    *out = (box_gpu_history_desc_t){
        .target = ctx->t->handle,
        .view = ctx->v->view,
        .consumer = BOX_GPU_HISTORY_BLOOM,
        .entity = e->entity,
        .dimension = WGPUTextureDimension_2D,
        .width = s->width,
        .height = s->height,
        .depth = 1,
        .format = BOX_GPU_HDR_FORMAT
    };
}

/** Blend the first mip of a bloom with the previous frame into the write image of its history.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param s The state
 * @param desc The key of the history pair
 * @param h The history images of the frame
 * @param first The first mip of the bloom
 * @return The image the composite reads, the first mip when the history pass did not run
 */
static WGPUTextureView box_gpu_fx_bloom_history(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    box_gpu_fx_state_t *s,
    const box_gpu_history_desc_t *desc,
    const box_gpu_history_t *h,
    WGPUTextureView first)
{
    WGPUTextureView result = first;
    bool drawn = box_gpu_fx_draw(gpu, ctx, &(box_gpu_fx_pass_t){
        .shader = BOX_RENDER_SHADER_BLOOM,
        .entry = "history",
        .input = first,
        .aux = h->read,
        .uniforms = s->uniforms,
        .output = h->write,
        .format = BOX_GPU_HDR_FORMAT,
        .blend = BOX_GPU_FX_REPLACE
    });
    if (drawn) {
        result = h->write;
    } else {
        box_gpu_history_discard(gpu, desc);
    }

    return result;
}

/** Entry points of the bloom shader, by the entry index of a dispatch */
static const char *box_gpu_fx_bloom_entries[BOX_GPU_BLOOM_ENTRIES] = {
    "downsample_first", "downsample_first_tent", "downsample", "downsample_fit", "upsample"
};

/** Create the compute pipelines of the bloom shader when it is new or was recompiled.
 *
 * @param gpu The backend
 * @return Whether every bloom pipeline exists
 */
static bool box_gpu_fx_bloom_pipelines(
    box_gpu_t *gpu)
{
    box_gpu_effects_t *fx = gpu->effects;
    box_gpu_compute_entry_t entries[BOX_GPU_BLOOM_ENTRIES];
    int32_t i;
    for (i = 0; i < BOX_GPU_BLOOM_ENTRIES; i ++) {
        entries[i] = (box_gpu_compute_entry_t){
            fx->bloom_pipeline_layout, box_gpu_fx_bloom_entries[i]
        };
    }

    return box_gpu_compute_set_update(gpu, &fx->bloom, BOX_RENDER_SHADER_BLOOM, entries,
        BOX_GPU_BLOOM_ENTRIES);
}

/** Record one dispatch of a bloom, reusing the bind group the state keeps for its views.
 *
 * @param gpu The backend
 * @param cp The compute pass
 * @param frame Frame of the packet
 * @param s The state
 * @param entry Index of the entry point in box_gpu_fx_bloom_entries
 * @param input View it reads
 * @param aux Second view it reads, NULL for none
 * @param output View it writes
 * @param step Upsample step whose blend it reads, 0 for none
 * @param width Width it writes
 * @param height Height it writes
 */
static void box_gpu_fx_bloom_dispatch(
    box_gpu_t *gpu,
    WGPUComputePassEncoder cp,
    int64_t frame,
    box_gpu_fx_state_t *s,
    int32_t entry,
    WGPUTextureView input,
    WGPUTextureView aux,
    WGPUTextureView output,
    int32_t step,
    uint32_t width,
    uint32_t height)
{
    box_gpu_effects_t *fx = gpu->effects;
    WGPUBindGroupEntry entries[6] = {
        { .binding = 0, .textureView = input },
        { .binding = 1, .sampler = gpu->sampler },
        { .binding = 2, .buffer = s->uniforms, .size = BOX_GPU_FX_UNIFORMS },
        { .binding = 4, .textureView = aux ? aux : fx->placeholder_view },
        { .binding = 5, .textureView = output },
        { .binding = 6, .buffer = s->steps, .offset = (uint64_t)step * BOX_GPU_BLOOM_STEP,
            .size = 4 * sizeof(float) }
    };
    WGPUBindGroup group = box_gpu_group_find(gpu, &s->groups, frame, fx->bloom_layout,
        entries, 6);

    width = width ? width : 1;
    height = height ? height : 1;
    box_gpu_compute_bind_pipeline(cp, box_gpu_compute_set_pipeline(&fx->bloom, entry));
    box_gpu_compute_bind_group(cp, 0, group, 0, NULL);
    box_gpu_compute_dispatch(cp,
        (width + BOX_GPU_BLOOM_GROUP - 1) / BOX_GPU_BLOOM_GROUP,
        (height + BOX_GPU_BLOOM_GROUP - 1) / BOX_GPU_BLOOM_GROUP, 1);
}

/** Record the passes of a bloom: halve the image, downsample it through the prefilter levels
 * into the mip chain, upsample back up and add the first mip to the image.
 *
 * The first halving uses a cheaper filter when it is halved again, which smooths it further.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param e The pass
 * @return Whether the image was written to the output
 */
static bool box_gpu_fx_bloom(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e)
{
    const Bloom *b = &e->bloom;
    box_gpu_bloom_uniforms_t u;
    box_gpu_fx_state_t *s = box_gpu_fx_state(gpu, ctx, e->entity, (int32_t)e->kind);
    float steps[BOX_GPU_BLOOM_MIPS * BOX_GPU_BLOOM_STEP / sizeof(float)] = {0};
    uint32_t hw, hh;
    int32_t i, last;
    box_gpu_history_desc_t desc;
    box_gpu_history_t h = {0};
    bool result = false, temporal = false;
    int64_t frame = ctx->packet->frame;
    box_gpu_fx_bloom_mips(gpu, ctx, s, b);
    hw = s->render_width >> 1;
    hh = s->render_height >> 1;
    if (!box_gpu_fx_bloom_pipelines(gpu)) {
        goto done;
    }

    if (!s->steps) {
        s->steps = box_gpu_fx_buffer(gpu, BOX_GPU_BLOOM_MIPS * BOX_GPU_BLOOM_STEP,
            WGPUBufferUsage_Uniform);
    }

    box_gpu_fx_bloom_history_desc(ctx, e, s, &desc);
    temporal = b->temporal > 0 && box_gpu_history_acquire(gpu, ctx->packet, &desc, &h);
    box_gpu_fx_bloom_settings(s, b, h.valid, &u);
    box_gpu_fx_uniforms(gpu, s, &u, sizeof(u));
    last = s->mip_count - 1;
    for (i = 1; i <= last; i ++) {
        steps[i * BOX_GPU_BLOOM_STEP / sizeof(float)] =
            box_gpu_fx_bloom_blend(b, (float)i, (float)last);
    }

    box_gpu_queue_write_buffer(gpu->queue, s->steps, 0, steps,
        (size_t)s->mip_count * BOX_GPU_BLOOM_STEP);

    WGPUComputePassEncoder cp = box_gpu_compute_pass(gpu, ctx->encoder, NULL, "bloom");
    if (s->prefilter_count) {
        box_gpu_fx_bloom_dispatch(gpu, cp, frame, s, s->prefilter_count > 1 ? 1 : 0, ctx->input,
            NULL, s->prefilter_mips[0], 0, hw, hh);
        for (i = 1; i < s->prefilter_count; i ++) {
            box_gpu_fx_bloom_dispatch(gpu, cp, frame, s, 2, s->prefilter_mips[i - 1], NULL,
                s->prefilter_mips[i], 0, hw >> i, hh >> i);
        }

        box_gpu_fx_bloom_dispatch(gpu, cp, frame, s, 3, s->prefilter_mips[s->prefilter_count - 1],
            NULL, s->mips[0], 0, s->width, s->height);
    } else {
        box_gpu_fx_bloom_dispatch(gpu, cp, frame, s, 0, ctx->input, NULL, s->mips[0], 0,
            s->width, s->height);
    }

    for (i = 1; i <= last; i ++) {
        box_gpu_fx_bloom_dispatch(gpu, cp, frame, s, 2, s->mips[i - 1], NULL, s->mips[i], 0,
            s->width >> i, s->height >> i);
    }

    for (i = last; i > 0; i --) {
        box_gpu_fx_bloom_dispatch(gpu, cp, frame, s, 4, i == last ? s->mips[i] : s->up_mips[i],
            s->mips[i - 1], s->up_mips[i - 1], i, s->width >> (i - 1), s->height >> (i - 1));
    }

    box_gpu_compute_pass_end(cp);

    WGPUTextureView first = last > 0 ? s->up_mips[0] : s->mips[0];
    WGPUTextureView glow = temporal
        ? box_gpu_fx_bloom_history(gpu, ctx, s, &desc, &h, first)
        : first;
    result = box_gpu_fx_draw(gpu, ctx, &(box_gpu_fx_pass_t){
        .shader = BOX_RENDER_SHADER_BLOOM,
        .entry = "composite",
        .input = ctx->input,
        .aux = glow,
        .uniforms = s->uniforms,
        .output = ctx->output,
        .format = ctx->format,
        .blend = ctx->blend
    });
done:
    return result;
}

/** Create the area and search textures of the device and the edge and weight images of the
 * target when they do not exist yet.
 *
 * @param gpu The backend
 * @param ft The images of the target, at its render size
 */
static void box_gpu_fx_smaa_images(
    box_gpu_t *gpu,
    box_gpu_fx_target_t *ft)
{
    box_gpu_effects_t *fx = gpu->effects;
    if (!fx->smaa_area) {
        fx->smaa_area = box_gpu_smaa_area(gpu);
        fx->smaa_area_view = wgpuTextureCreateView(fx->smaa_area, NULL);
        fx->smaa_search = box_gpu_smaa_search(gpu);
        fx->smaa_search_view = wgpuTextureCreateView(fx->smaa_search, NULL);
    }

    if (!ft->smaa_edges) {
        ft->smaa_edges = box_gpu_fx_texture(gpu, (uint32_t)ft->width, (uint32_t)ft->height,
            BOX_GPU_SMAA_EDGES_FORMAT, 1);
        ft->smaa_edges_view = wgpuTextureCreateView(ft->smaa_edges, NULL);
        ft->smaa_weights = box_gpu_fx_texture(gpu, (uint32_t)ft->width, (uint32_t)ft->height,
            BOX_GPU_SMAA_WEIGHTS_FORMAT, 1);
        ft->smaa_weights_view = wgpuTextureCreateView(ft->smaa_weights, NULL);
    }
}

/** Record the passes of SMAA 1x: the color edges of the image into the edge image, the
 * blending weights of the edges into the weight image, then the image blended with its
 * neighbors by the weights into the output.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param e The pass
 * @return Whether the image was written to the output
 */
static bool box_gpu_fx_smaa(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e)
{
    box_gpu_fx_target_t *ft = ctx->ft;
    const Smaa *a = &e->smaa;
    box_gpu_fx_state_t *s = box_gpu_fx_state(gpu, ctx, e->entity, (int32_t)e->kind);
    float w = (float)(ft->width > 0 ? ft->width : 1);
    float h = (float)(ft->height > 0 ? ft->height : 1);
    box_gpu_smaa_uniforms_t u = {
        .metrics = { 1.0f / w, 1.0f / h, w, h },
        .params = { a->threshold, (float)a->max_search_steps,
            (float)a->max_search_steps_diag, (float)a->corner_rounding / 100.0f }
    };
    bool result = false;
    box_gpu_fx_uniforms(gpu, s, &u, sizeof(u));
    box_gpu_fx_smaa_images(gpu, ft);
    WGPUBindGroupEntry entries[4] = {
        { .binding = 3, .textureView = gpu->effects->placeholder_view },
        { .binding = 4, .textureView = gpu->effects->smaa_area_view },
        { .binding = 5, .textureView = gpu->effects->smaa_search_view },
        { .binding = 6, .textureView = gpu->effects->placeholder_view }
    };
    box_gpu_fx_pass_t pass = {
        .shader = BOX_RENDER_SHADER_SMAA,
        .vertex = "edges_vs",
        .entry = "edges",
        .input = ctx->input,
        .uniforms = s->uniforms,
        .entries = entries,
        .entry_count = 4,
        .output = ft->smaa_edges_view,
        .format = BOX_GPU_SMAA_EDGES_FORMAT,
        .blend = BOX_GPU_FX_REPLACE
    };
    if (!box_gpu_fx_draw(gpu, ctx, &pass)) {
        goto done;
    }

    entries[0].textureView = ft->smaa_edges_view;
    pass.vertex = "weights_vs";
    pass.entry = "weights";
    pass.output = ft->smaa_weights_view;
    pass.format = BOX_GPU_SMAA_WEIGHTS_FORMAT;
    if (!box_gpu_fx_draw(gpu, ctx, &pass)) {
        goto done;
    }

    entries[3].textureView = ft->smaa_weights_view;
    pass.vertex = "blend_vs";
    pass.entry = "blend";
    pass.output = ctx->output;
    pass.format = ctx->format;
    pass.blend = ctx->blend;
    result = box_gpu_fx_draw(gpu, ctx, &pass);
done:
    return result;
}

/** Get the HDR images of a target, created or resized to its render size, and mark them as
 * used by the packet. The bind groups the passes of the last packet that used them did not use
 * are released.
 *
 * @param gpu The backend
 * @param t The target
 * @param packet The packet
 * @return The images
 */
static box_gpu_fx_target_t* box_gpu_fx_target(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_packet_t *packet)
{
    box_gpu_fx_target_t *result = t->effects;
    int32_t i;
    if (!result) {
        result = ecs_os_calloc_t(box_gpu_fx_target_t);
        ecs_vec_init_t(NULL, &result->groups, box_gpu_cached_group_t, 0);
        t->effects = result;
    }

    if (result->frame != packet->frame) {
        box_gpu_groups_sweep(&result->groups, result->frame);
        result->frame = packet->frame;
    }

    if (result->hdr[0] && result->width == t->desc.render_width &&
        result->height == t->desc.render_height)
    {
        goto done;
    }

    box_gpu_texture_release(&result->hdr[0], &result->hdr_views[0]);
    box_gpu_texture_release(&result->hdr[1], &result->hdr_views[1]);
    box_gpu_texture_release(&result->smaa_edges, &result->smaa_edges_view);
    box_gpu_texture_release(&result->smaa_weights, &result->smaa_weights_view);
    box_gpu_fx_dof_release(result);
    result->width = t->desc.render_width;
    result->height = t->desc.render_height;
    for (i = 0; i < 2; i ++) {
        result->hdr[i] = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
            .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding |
                WGPUTextureUsage_CopySrc,
            .dimension = WGPUTextureDimension_2D,
            .size = { (uint32_t)result->width, (uint32_t)result->height, 1 },
            .format = BOX_GPU_HDR_FORMAT,
            .mipLevelCount = 1,
            .sampleCount = 1
        });
        result->hdr_views[i] = wgpuTextureCreateView(result->hdr[i], NULL);
    }

done:
    return result;
}

WGPUTextureView box_gpu_effects_begin(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_packet_t *packet,
    const box_render_view_t *v)
{
    WGPUTextureView result = NULL;
    box_gpu_effects_t *fx = gpu->effects;
    if (!fx || v->effect_count <= 0 ||
        v->effect_first + v->effect_count > ecs_vec_count(&packet->effects))
    {
        goto done;
    }

    fx->current = box_gpu_fx_target(gpu, t, packet);
    result = fx->current->hdr_views[0];
done:
    return result;
}

WGPUTexture box_gpu_effects_image(
    box_gpu_t *gpu)
{
    box_gpu_effects_t *fx = gpu->effects;

    return fx && fx->current ? fx->current->hdr[0] : NULL;
}

/** Record a color grading pass, with its strip LUT once the backend has the image.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param e The pass
 * @return Whether the pass was recorded
 */
static bool box_gpu_fx_grading(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e)
{
    box_gpu_grading_uniforms_t u;
    box_gpu_fx_state_t *s = box_gpu_fx_state(gpu, ctx, e->entity, (int32_t)e->kind);
    WGPUTextureView lut = box_gpu_fx_grading_fill(gpu, e, &u);
    box_gpu_fx_uniforms(gpu, s, &u, sizeof(u));

    return box_gpu_fx_draw(gpu, ctx, &(box_gpu_fx_pass_t){
        .shader = BOX_RENDER_SHADER_GRADING,
        .entry = "fs",
        .input = ctx->input,
        .aux = lut,
        .uniforms = s->uniforms,
        .output = ctx->output,
        .format = ctx->format,
        .blend = ctx->blend
    });
}

/** Record a vignette pass.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param e The pass
 * @return Whether the pass was recorded
 */
static bool box_gpu_fx_vignette(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e)
{
    box_gpu_vignette_uniforms_t u;
    box_gpu_fx_state_t *s = box_gpu_fx_state(gpu, ctx, e->entity, (int32_t)e->kind);
    box_gpu_fx_vignette_fill(ctx, e, &u);
    box_gpu_fx_uniforms(gpu, s, &u, sizeof(u));

    return box_gpu_fx_draw(gpu, ctx, &(box_gpu_fx_pass_t){
        .shader = BOX_RENDER_SHADER_VIGNETTE,
        .entry = "fs",
        .input = ctx->input,
        .uniforms = s->uniforms,
        .output = ctx->output,
        .format = ctx->format,
        .blend = ctx->blend
    });
}

/** Record one effect pass of a chain.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param e The pass
 * @return Whether the pass wrote its output
 */
static bool box_gpu_fx_effect(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e)
{
    bool result = false;
    switch (e->kind) {
    case BOX_RENDER_EFFECT_TONEMAP:
    case BOX_RENDER_EFFECT_EXPOSURE:
        result = box_gpu_fx_tonemap(gpu, ctx, e, NULL, NULL);
        break;
    case BOX_RENDER_EFFECT_BLOOM:
        result = box_gpu_fx_bloom(gpu, ctx, e);
        break;
    case BOX_RENDER_EFFECT_FOG:
        result = box_gpu_fx_fog(gpu, ctx, e);
        break;
    case BOX_RENDER_EFFECT_SMAA:
        result = box_gpu_fx_smaa(gpu, ctx, e);
        break;
    case BOX_RENDER_EFFECT_FXAA:
        result = box_gpu_fx_fxaa(gpu, ctx, e);
        break;
    case BOX_RENDER_EFFECT_GRADING:
        result = box_gpu_fx_grading(gpu, ctx, e);
        break;
    case BOX_RENDER_EFFECT_VIGNETTE:
        result = box_gpu_fx_vignette(gpu, ctx, e);
        break;
    case BOX_RENDER_EFFECT_CHROMATIC_ABERRATION:
        result = box_gpu_fx_chromatic_aberration(gpu, ctx, e);
        break;
    case BOX_RENDER_EFFECT_DEPTH_OF_FIELD:
        result = box_gpu_fx_depth_of_field(gpu, ctx, e);
        break;
    default:
        break;
    }

    return result;
}

/** Get the color grading and vignette passes that follow a tone map pass of a view, which the
 * tone map pass applies itself.
 *
 * @param packet The packet
 * @param v The view
 * @param i Index of the pass among the effects of the view
 * @param grading Receives the grading pass, NULL for none
 * @param vignette Receives the vignette pass, NULL for none
 * @return Passes after the pass that it applies
 */
static int32_t box_gpu_fx_fused(
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    int32_t i,
    const box_render_effect_t **grading,
    const box_render_effect_t **vignette)
{
    const box_render_effect_t *e = ecs_vec_get_t(
        &packet->effects, box_render_effect_t, v->effect_first + i);
    int32_t result = 0;
    if (e->kind != BOX_RENDER_EFFECT_TONEMAP) {
        goto done;
    }

    if (i + result + 1 < v->effect_count && e[result + 1].kind == BOX_RENDER_EFFECT_GRADING) {
        result ++;
        *grading = &e[result];
    }

    if (i + result + 1 < v->effect_count && e[result + 1].kind == BOX_RENDER_EFFECT_VIGNETTE) {
        result ++;
        *vignette = &e[result];
    }

done:
    return result;
}

void box_gpu_effects_run(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    int32_t slot,
    WGPUTextureView color)
{
    box_gpu_effects_t *fx = gpu->effects;
    box_gpu_fx_target_t *ft = fx ? fx->current : NULL;
    box_gpu_fx_blend_t final = v->clear.enabled ? BOX_GPU_FX_REPLACE : BOX_GPU_FX_OVER;
    int32_t i, current = 0;
    bool written = false;
    if (!ft) {
        goto done;
    }

    box_gpu_fx_ctx_t ctx = {
        .t = t,
        .ft = ft,
        .state = box_gpu_view_state(gpu, t, v),
        .encoder = encoder,
        .packet = packet,
        .v = v,
        .view_offset = (uint64_t)slot * BOX_GPU_VIEW_STRIDE
    };
    for (i = 0; i < v->effect_count; i ++) {
        const box_render_effect_t *e = ecs_vec_get_t(
            &packet->effects, box_render_effect_t, v->effect_first + i);
        bool last = i == v->effect_count - 1;
        const box_render_effect_t *grading = NULL, *vignette = NULL;
        int32_t fused = box_gpu_fx_fused(packet, v, i, &grading, &vignette);
        if (fused) {
            last = i + fused == v->effect_count - 1;
        }

        ctx.input = ft->hdr_views[current];
        ctx.output = last ? color : ft->hdr_views[current ^ 1];
        ctx.format = last ? t->format : BOX_GPU_HDR_FORMAT;
        ctx.blend = last ? final : BOX_GPU_FX_REPLACE;
        if (!i && e->kind == BOX_RENDER_EFFECT_FOG && box_gpu_fog_volumes_height_fog(gpu, t, v)) {
            continue;
        }

        if (fused && box_gpu_fx_tonemap(gpu, &ctx, e, grading, vignette)) {
            i += fused;
        } else if (fused || !box_gpu_fx_effect(gpu, &ctx, e)) {
            continue;
        }

        if (last) {
            written = true;
        } else {
            current ^= 1;
        }
    }

    if (!written) {
        ctx.input = ft->hdr_views[current];
        ctx.output = color;
        ctx.format = t->format;
        ctx.blend = final;
        box_gpu_fx_tonemap(gpu, &ctx, NULL, NULL, NULL);
    }

    fx->current = NULL;
done:
    return;
}

#endif
