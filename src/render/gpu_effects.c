/**
 * @file render/gpu_effects.c
 * @brief Effect passes of the webgpu backend: the images of the chains, the chain and its state.
 *
 * A view renders into an HDR image; pointwise effects add steps one resolve pass applies to it
 * (resolve.wgsl, post.wgsl), an auto exposure applies the steps before it to what it reads. A
 * bloom or a pass that reads neighbors resolves the steps first, 8 bits once tone mapped.
 *
 * State kept across frames, such as an adapted exposure, is keyed by target, view and effect
 * entity; a bloom keeps a pair of history textures (gpu_history.c).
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
    l->layout = box_gpu_bind_layout_create(gpu,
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

/** Describe the bindings of the steps of a chain (16 to 24 of post.wgsl).
 *
 * @param stage Stage that reads them
 * @param out Receives BOX_GPU_FX_POST_BINDINGS entries
 */
static void box_gpu_fx_post_layout(
    WGPUShaderStage stage,
    WGPUBindGroupLayoutEntry *out)
{
    out[0] = box_gpu_entry_uniform(16, stage, sizeof(box_gpu_post_uniforms_t));
    out[1] = box_gpu_entry_sampler(17, stage, WGPUSamplerBindingType_Filtering);
    out[2] = box_gpu_entry_texture(18, stage, WGPUTextureSampleType_Depth,
        WGPUTextureViewDimension_2D);
    out[3] = box_gpu_entry_texture(19, stage, WGPUTextureSampleType_Float,
        WGPUTextureViewDimension_2D);
    out[4] = box_gpu_entry_readonly(20, stage, 0);
    out[5] = box_gpu_entry_texture(21, stage, WGPUTextureSampleType_Float,
        WGPUTextureViewDimension_3D);
    out[6] = box_gpu_entry_texture(22, stage, WGPUTextureSampleType_Float,
        WGPUTextureViewDimension_2D);
    out[7] = box_gpu_entry_uniform(23, stage, sizeof(box_gpu_view_uniforms_t));
    out[8] = box_gpu_entry_texture(24, stage, WGPUTextureSampleType_Float,
        WGPUTextureViewDimension_2D);
}

/** Create a bind group layout of entries followed by the bindings of the steps of a chain, and
 * its pipeline layout.
 *
 * @param gpu The backend
 * @param entries The bindings of the shader, room for BOX_GPU_FX_POST_BINDINGS more after them
 * @param count Bindings of the shader
 * @param stage Stage that reads the steps
 * @param pipeline_layout Receives the pipeline layout
 * @return The bind group layout
 */
static WGPUBindGroupLayout box_gpu_fx_post_layout_create(
    box_gpu_t *gpu,
    WGPUBindGroupLayoutEntry *entries,
    uint32_t count,
    WGPUShaderStage stage,
    WGPUPipelineLayout *pipeline_layout)
{
    box_gpu_fx_post_layout(stage, entries + count);
    WGPUBindGroupLayout result = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){
            .entryCount = count + BOX_GPU_FX_POST_BINDINGS,
            .entries = entries
        });
    *pipeline_layout = box_gpu_pipeline_layout1(gpu, result);

    return result;
}

void box_gpu_effects_init(
    box_gpu_t *gpu)
{
    box_gpu_effects_t *fx = ecs_os_calloc_t(box_gpu_effects_t);
    WGPUShaderStage frag = WGPUShaderStage_Fragment;
    WGPUShaderStage comp = WGPUShaderStage_Compute;
    WGPUBindGroupLayoutEntry smaa[4] = {
        box_gpu_entry_texture(3, frag, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D),
        box_gpu_entry_texture(4, frag, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D),
        box_gpu_entry_texture(5, frag, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D),
        box_gpu_entry_texture(6, frag, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D)
    };
    WGPUBindGroupLayoutEntry resolve[1 + BOX_GPU_FX_POST_BINDINGS] = {
        box_gpu_entry_texture(0, frag, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D)
    };
    WGPUBindGroupLayoutEntry measure[4 + BOX_GPU_FX_POST_BINDINGS] = {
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
    box_gpu_fx_layout_t *l = fx->layouts;
    float unit[4] = { 0.0f, 1.0f, 0.0f, 0.0f };
    box_gpu_fx_layout_init(gpu, l ++, BOX_RENDER_SHADER_FXAA, 0, frag, NULL, 0);
    box_gpu_fx_layout_init(gpu, l ++, BOX_RENDER_SHADER_CHROMATIC_ABERRATION, 0, frag, NULL, 0);
    box_gpu_fx_layout_init(gpu, l ++, BOX_RENDER_SHADER_DEPTH_OF_FIELD,
        BOX_GPU_FX_DEPTH | BOX_GPU_FX_AUX, frag, NULL, 0);
    box_gpu_fx_layout_init(gpu, l ++, BOX_RENDER_SHADER_BLOOM, BOX_GPU_FX_AUX, frag, NULL, 0);
    box_gpu_fx_layout_init(gpu, l ++, BOX_RENDER_SHADER_SMAA, 0, frag | WGPUShaderStage_Vertex,
        smaa, 4);
    ecs_assert(l == fx->layouts + BOX_GPU_FX_LAYOUTS, ECS_INTERNAL_ERROR, NULL);
    fx->resolve_layout = box_gpu_fx_post_layout_create(gpu, resolve, 1, frag,
        &fx->resolve_pipeline_layout);
    fx->measure_layout = box_gpu_fx_post_layout_create(gpu, measure, 4, comp,
        &fx->measure_pipeline_layout);
    fx->bloom_layout = box_gpu_bind_layout_create(gpu, &(WGPUBindGroupLayoutDescriptor){
        .entryCount = 6,
        .entries = bloom
    });
    fx->bloom_pipeline_layout = box_gpu_pipeline_layout1(gpu, fx->bloom_layout);
    fx->placeholder_view = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = BOX_GPU_HDR_FORMAT
    });
    fx->placeholder_3d_view = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = BOX_GPU_TONY_FORMAT,
        .dimension = WGPUTextureViewDimension_3D
    });
    fx->placeholder_depth_view = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = BOX_GPU_DEPTH_FORMAT
    });
    fx->unit_exposure = box_gpu_fx_buffer(gpu, sizeof(unit), WGPUBufferUsage_Storage);
    box_gpu_queue_write_buffer(gpu->queue, fx->unit_exposure, 0, unit, sizeof(unit));
    ecs_vec_init_t(NULL, &fx->pipelines, box_gpu_fx_pipeline_t, 0);
    ecs_vec_init_t(NULL, &fx->specialized, box_gpu_fx_specialized_t, 0);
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

/** Release the images of a target.
 *
 * @param ft The images
 */
static void box_gpu_fx_images_release(
    box_gpu_fx_target_t *ft)
{
    int32_t i;
    for (i = 0; i < BOX_GPU_FX_IMAGES; i ++) {
        BOX_GPU_RELEASE(ft->encoded[i], wgpuTextureViewRelease);
        box_gpu_texture_release(&ft->images[i], &ft->views[i]);
    }

    box_gpu_texture_release(&ft->smaa_edges, &ft->smaa_edges_view);
    box_gpu_texture_release(&ft->smaa_weights, &ft->smaa_weights_view);
    box_gpu_texture_release(&ft->smaa_stencil, &ft->smaa_stencil_view);
    box_gpu_fx_dof_release(ft);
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

    box_gpu_fx_images_release(ft);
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
    for (i = 0; i < ecs_vec_count(&fx->specialized); i ++) {
        box_gpu_fx_specialized_t *sp = ecs_vec_get_t(&fx->specialized,
            box_gpu_fx_specialized_t, i);
        box_gpu_compute_set_release(&sp->measure);
    }

    ecs_vec_fini_t(NULL, &fx->specialized, box_gpu_fx_specialized_t);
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
    wgpuPipelineLayoutRelease(fx->resolve_pipeline_layout);
    wgpuBindGroupLayoutRelease(fx->resolve_layout);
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

/** Fill the override constants of a set of steps: step0 to step7 of post.wgsl.
 *
 * @param steps The steps, 4 bits each, the first in the lowest bits
 * @param out Receives BOX_GPU_POST_STEPS constants
 */
static void box_gpu_fx_constants(
    uint32_t steps,
    WGPUConstantEntry *out)
{
    static const char *keys[BOX_GPU_POST_STEPS] = {
        "step0", "step1", "step2", "step3", "step4", "step5", "step6", "step7"
    };
    int32_t i;
    for (i = 0; i < BOX_GPU_POST_STEPS; i ++) {
        out[i] = (WGPUConstantEntry){
            .key = { .data = keys[i], .length = WGPU_STRLEN },
            .value = (double)((steps >> (4 * i)) & 15u)
        };
    }
}

/** Get the compute pipelines of the entry points that apply a set of steps, created the first
 * time a chain applies it.
 *
 * @param gpu The backend
 * @param steps The steps
 * @return The pipelines
 */
static box_gpu_fx_specialized_t* box_gpu_fx_specialized(
    box_gpu_t *gpu,
    uint32_t steps)
{
    box_gpu_effects_t *fx = gpu->effects;
    box_gpu_fx_specialized_t *result = NULL;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&fx->specialized); i ++) {
        result = ecs_vec_get_t(&fx->specialized, box_gpu_fx_specialized_t, i);
        if (result->steps == steps) {
            goto done;
        }
    }

    result = ecs_vec_append_t(NULL, &fx->specialized, box_gpu_fx_specialized_t);
    ecs_os_memset_t(result, 0, box_gpu_fx_specialized_t);
    result->steps = steps;
done:
    return result;
}

/** Get the pipeline of an effect entry point, created on first use and again when its shader
 * was recompiled, keeping the previous one until then, with the layout of its shader.
 *
 * @param gpu The backend
 * @param pass The pass
 * @param layout Pipeline layout of the pass
 * @param steps The steps of a resolve pass, 0 for another pass
 * @return The pipeline, NULL while the shader has no module
 */
static WGPURenderPipeline box_gpu_fx_pipeline(
    box_gpu_t *gpu,
    const box_gpu_fx_pass_t *pass,
    WGPUPipelineLayout layout,
    uint32_t steps)
{
    box_gpu_effects_t *fx = gpu->effects;
    box_gpu_fx_pipeline_t *found = NULL;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&fx->pipelines); i ++) {
        box_gpu_fx_pipeline_t *p = ecs_vec_get_t(&fx->pipelines, box_gpu_fx_pipeline_t, i);
        if (p->shader == pass->shader && p->format == pass->format &&
            p->blend == pass->blend && p->stencil == pass->stencil && p->steps == steps &&
            !strcmp(p->entry, pass->entry))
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
        found->stencil = pass->stencil;
        found->steps = steps;
    }

    WGPUConstantEntry constants[BOX_GPU_POST_STEPS];
    box_gpu_fx_constants(steps, constants);

    return box_gpu_render_stage(gpu, &found->stage, &(box_gpu_pass_desc_t){
        .shader = pass->shader,
        .layout = layout,
        .vertex = pass->vertex,
        .fragment = pass->entry,
        .format = pass->format,
        .blend = pass->blend == BOX_GPU_FX_OVER ? &box_gpu_blend_over : NULL,
        .stencil = pass->stencil == BOX_GPU_FX_MARK ? WGPUCompareFunction_Always
            : pass->stencil == BOX_GPU_FX_MASKED ? WGPUCompareFunction_Equal
            : WGPUCompareFunction_Undefined,
        .stencil_pass = pass->stencil == BOX_GPU_FX_MARK
            ? WGPUStencilOperation_Replace : WGPUStencilOperation_Keep,
        .depth_format = pass->stencil ? BOX_GPU_SMAA_STENCIL_FORMAT : WGPUTextureFormat_Undefined,
        .constants = pass->shader == BOX_RENDER_SHADER_RESOLVE ? constants : NULL,
        .constant_count = pass->shader == BOX_RENDER_SHADER_RESOLVE ? BOX_GPU_POST_STEPS : 0
    });
}

/** Record a fullscreen pass with its pipeline and bind group. A pass that marks the stencil of
 * the SMAA edges clears it first, a masked pass shades the marked pixels alone.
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
    const char *label = box_gpu_shader_label(gpu, box_gpu_shader_get(gpu, pass->shader));
    if (!pass->stencil) {
        box_gpu_fullscreen_pass(gpu, ctx->encoder, &(box_gpu_fullscreen_t){
            .view = pass->output,
            .load = pass->blend == BOX_GPU_FX_REPLACE ? WGPULoadOp_Clear : WGPULoadOp_Load,
            .pipeline = pipeline,
            .group = group,
            .label = label
        });
        goto done;
    }

    bool mark = pass->stencil == BOX_GPU_FX_MARK;
    WGPURenderPassColorAttachment color = {
        .view = pass->output,
        .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
        .loadOp = WGPULoadOp_Clear,
        .storeOp = WGPUStoreOp_Store
    };
    WGPURenderPassDepthStencilAttachment stencil = {
        .view = ctx->ft->smaa_stencil_view,
        .stencilLoadOp = mark ? WGPULoadOp_Clear : WGPULoadOp_Load,
        .stencilStoreOp = mark ? WGPUStoreOp_Store : WGPUStoreOp_Discard,
        .stencilClearValue = 0
    };
    WGPURenderPassEncoder rp = box_gpu_render_pass(gpu, ctx->encoder,
        &(WGPURenderPassDescriptor){
            .colorAttachmentCount = 1,
            .colorAttachments = &color,
            .depthStencilAttachment = &stencil
        }, label);
    box_gpu_pass_bind_pipeline(rp, pipeline);
    box_gpu_pass_bind_group(rp, 0, group, 0, NULL);
    wgpuRenderPassEncoderSetStencilReference(rp, 1);
    box_gpu_pass_draw(rp, 3, 1, 0, 0);
    wgpuRenderPassEncoderEnd(rp);
    wgpuRenderPassEncoderRelease(rp);
done:
    return;
}

bool box_gpu_fx_draw(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_gpu_fx_pass_t *pass)
{
    box_gpu_effects_t *fx = gpu->effects;
    const box_gpu_fx_layout_t *l = box_gpu_fx_layout(fx, pass->shader);
    WGPURenderPipeline pipeline = box_gpu_fx_pipeline(gpu, pass, l->pipeline_layout, 0);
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

/** Get the kind bit of a step: both tone maps are of one kind.
 *
 * @param step The step
 * @return The bit
 */
static uint32_t box_gpu_fx_step_kind(
    box_gpu_post_step_t step)
{
    return 1u << (step == BOX_GPU_POST_TONY ? BOX_GPU_POST_PBR_NEUTRAL : step);
}

void box_gpu_fx_step_add(
    box_gpu_fx_program_t *p,
    box_gpu_post_step_t step)
{
    ecs_assert(p->count < BOX_GPU_POST_STEPS, ECS_INTERNAL_ERROR, NULL);
    ecs_assert(!(p->kinds & box_gpu_fx_step_kind(step)), ECS_INTERNAL_ERROR, NULL);
    p->steps |= (uint32_t)step << (4 * p->count);
    p->kinds |= box_gpu_fx_step_kind(step);
    p->count ++;
}

/** Get the state that holds the uniforms of the next resolve pass of a chain.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @return The state
 */
static box_gpu_fx_state_t* box_gpu_fx_resolve_state(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx)
{
    return box_gpu_fx_state(gpu, ctx, (ecs_entity_t)ctx->resolves, BOX_GPU_FX_RESOLVE);
}

/** Fill the bindings of the steps of a chain (16 to 24 of post.wgsl) as its steps are so far:
 * the resources of a step it does not hold yet are placeholders, so a pass that reads the image
 * as of a later step binds none of the resources it writes.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param out Receives BOX_GPU_FX_POST_BINDINGS entries
 */
static void box_gpu_fx_post_entries(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    WGPUBindGroupEntry *out)
{
    box_gpu_effects_t *fx = gpu->effects;
    const box_gpu_fx_program_t *p = ctx->program;
    WGPUBuffer uniforms = box_gpu_fx_resolve_state(gpu, ctx)->uniforms;
    WGPUBindGroupEntry entries[BOX_GPU_FX_POST_BINDINGS] = {
        { .binding = 16, .buffer = uniforms, .size = sizeof(box_gpu_post_uniforms_t) },
        { .binding = 17, .sampler = gpu->sampler },
        {
            .binding = 18,
            .textureView = ctx->t->depth_view ? ctx->t->depth_view : fx->placeholder_depth_view
        },
        { .binding = 19, .textureView = p->glow ? p->glow : fx->placeholder_view },
        {
            .binding = 20,
            .buffer = p->exposure ? p->exposure : fx->unit_exposure,
            .size = 4 * sizeof(float)
        },
        { .binding = 21, .textureView = p->tony ? p->tony : fx->placeholder_3d_view },
        { .binding = 22, .textureView = p->lut ? p->lut : fx->placeholder_view },
        {
            .binding = 23,
            .buffer = gpu->view_buffer,
            .offset = ctx->view_offset,
            .size = sizeof(box_gpu_view_uniforms_t)
        },
        { .binding = 24, .textureView = p->sky ? p->sky : fx->placeholder_view }
    };
    ecs_os_memcpy_n(out, entries, WGPUBindGroupEntry, BOX_GPU_FX_POST_BINDINGS);
}

/** Record a resolve pass: the steps of a chain applied to its image, written to the output of
 * the chain, and start the next steps empty.
 *
 * @param gpu The backend
 * @param ctx The chain, the output set
 * @return Whether the pass was recorded, false while its shader has no module
 */
static bool box_gpu_fx_resolve(
    box_gpu_t *gpu,
    box_gpu_fx_ctx_t *ctx)
{
    box_gpu_effects_t *fx = gpu->effects;
    box_gpu_fx_program_t *p = ctx->program;
    box_gpu_fx_pass_t pass = {
        .shader = BOX_RENDER_SHADER_RESOLVE,
        .entry = "fs",
        .output = ctx->output,
        .format = ctx->format,
        .blend = ctx->blend
    };
    WGPURenderPipeline pipeline = box_gpu_fx_pipeline(gpu, &pass, fx->resolve_pipeline_layout,
        p->steps);
    WGPUBindGroupEntry entries[1 + BOX_GPU_FX_POST_BINDINGS] = {
        { .binding = 0, .textureView = ctx->input }
    };
    box_gpu_fx_uniforms(gpu, box_gpu_fx_resolve_state(gpu, ctx), &p->u, sizeof(p->u));
    if (pipeline) {
        box_gpu_fx_post_entries(gpu, ctx, entries + 1);
        WGPUBindGroup group = box_gpu_group_find(gpu, &ctx->ft->groups, ctx->packet->frame,
            fx->resolve_layout, entries, 1 + BOX_GPU_FX_POST_BINDINGS);
        box_gpu_fx_record(gpu, ctx, &pass, pipeline, group);
    }

    ecs_os_memset_t(p, 0, box_gpu_fx_program_t);
    ctx->resolves ++;

    return pipeline != NULL;
}

/** Get the exposure compute pipelines, created again when the exposure shader was recompiled;
 * the previous ones stay until the new ones exist.
 *
 * @param gpu The backend
 * @param steps The steps of the chain the histogram applies
 * @param out Receives the pipelines that apply the steps
 * @return Whether both pipelines exist
 */
static bool box_gpu_fx_measure_pipelines(
    box_gpu_t *gpu,
    uint32_t steps,
    box_gpu_fx_specialized_t **out)
{
    box_gpu_effects_t *fx = gpu->effects;
    WGPUConstantEntry constants[BOX_GPU_POST_STEPS];
    box_gpu_fx_constants(steps, constants);
    box_gpu_compute_entry_t histogram = {
        .layout = fx->measure_pipeline_layout,
        .entry = "histogram_main",
        .constants = constants,
        .constant_count = BOX_GPU_POST_STEPS
    };
    box_gpu_compute_entry_t adapt = {
        .layout = fx->measure_pipeline_layout,
        .entry = "adapt_main"
    };
    *out = box_gpu_fx_specialized(gpu, steps);
    bool result = box_gpu_compute_set_update(gpu, &(*out)->measure, BOX_RENDER_SHADER_EXPOSURE,
        &histogram, 1);

    return box_gpu_compute_set_update(gpu, &fx->measure, BOX_RENDER_SHADER_EXPOSURE, &adapt, 1) &&
        result;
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

/** Measure the brightness of the image as of the steps of the chain and adapt the exposure of
 * an effect.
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
    box_gpu_fx_specialized_t *sp = NULL;
    WGPUBuffer result = NULL;
    if (!box_gpu_fx_measure_pipelines(gpu, ctx->program->steps, &sp)) {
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
    WGPUBindGroupEntry entries[4 + BOX_GPU_FX_POST_BINDINGS] = {
        { .binding = 0, .textureView = ctx->input },
        { .binding = 1, .buffer = s->histogram,
            .size = BOX_GPU_EXPOSURE_BINS * sizeof(uint32_t) },
        { .binding = 2, .buffer = s->exposure, .size = 4 * sizeof(float) },
        { .binding = 3, .buffer = s->uniforms, .size = BOX_GPU_FX_UNIFORMS }
    };
    box_gpu_fx_post_entries(gpu, ctx, entries + 4);
    WGPUBindGroup group = box_gpu_group_find(gpu, &ctx->ft->groups, ctx->packet->frame,
        fx->measure_layout, entries, 4 + BOX_GPU_FX_POST_BINDINGS);
    w = (w + stride - 1) / stride;
    h = (h + stride - 1) / stride;
    WGPUComputePassEncoder cp = box_gpu_compute_pass(gpu, ctx->encoder, NULL, "auto exposure");
    box_gpu_compute_bind_group(cp, 0, group, 0, NULL);
    box_gpu_compute_bind_pipeline(cp, box_gpu_compute_set_pipeline(&sp->measure, 0));
    box_gpu_compute_dispatch(cp,
        (w + BOX_GPU_EXPOSURE_GROUP - 1) / BOX_GPU_EXPOSURE_GROUP,
        (h + BOX_GPU_EXPOSURE_GROUP - 1) / BOX_GPU_EXPOSURE_GROUP, 1);
    box_gpu_compute_bind_pipeline(cp, box_gpu_compute_set_pipeline(&fx->measure, 0));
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

/** Add the steps of a tone map or exposure pass to the steps of a chain: the adapted exposure
 * of the image as of the steps so far, then the tone map.
 *
 * @param gpu The backend
 * @param ctx The chain, whose steps have neither an exposure nor a tone map
 * @param e The pass
 */
static void box_gpu_fx_tonemap(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e)
{
    box_gpu_fx_program_t *p = ctx->program;
    WGPUBuffer exposure = e->exposure ? box_gpu_fx_measure(gpu, ctx, e) : NULL;
    if (exposure) {
        p->exposure = exposure;
        box_gpu_fx_step_add(p, BOX_GPU_POST_EXPOSURE);
    }

    if (e->kind == BOX_RENDER_EFFECT_TONEMAP) {
        p->tony = e->tonemap == TonemapOperatorTonyMcMapface ? box_gpu_fx_tony(gpu) : NULL;
        box_gpu_fx_step_add(p, p->tony ? BOX_GPU_POST_TONY : BOX_GPU_POST_PBR_NEUTRAL);
    }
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

/** Record the passes of a bloom and add its composite to the steps of the chain: halve the
 * image, downsample it through the prefilter levels into the mip chain and upsample back up
 * into the first mip, which the step adds to the image.
 *
 * The first halving uses a cheaper filter when it is halved again, which smooths it further.
 *
 * @param gpu The backend
 * @param ctx The chain, without steps
 * @param e The pass
 */
static void box_gpu_fx_bloom(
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
    bool temporal = false;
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
        box_gpu_fx_bloom_dispatch(gpu, cp, frame, s, s->prefilter_count > 1 ? 1 : 0,
            ctx->input, NULL, s->prefilter_mips[0], 0, hw, hh);
        for (i = 1; i < s->prefilter_count; i ++) {
            box_gpu_fx_bloom_dispatch(gpu, cp, frame, s, 2, s->prefilter_mips[i - 1], NULL,
                s->prefilter_mips[i], 0, hw >> i, hh >> i);
        }

        box_gpu_fx_bloom_dispatch(gpu, cp, frame, s, 3,
            s->prefilter_mips[s->prefilter_count - 1], NULL, s->mips[0], 0, s->width,
            s->height);
    } else {
        box_gpu_fx_bloom_dispatch(gpu, cp, frame, s, 0, ctx->input, NULL, s->mips[0], 0,
            s->width, s->height);
    }

    for (i = 1; i <= last; i ++) {
        box_gpu_fx_bloom_dispatch(gpu, cp, frame, s, 2, s->mips[i - 1], NULL, s->mips[i], 0,
            s->width >> i, s->height >> i);
    }

    for (i = last; i > 0; i --) {
        box_gpu_fx_bloom_dispatch(gpu, cp, frame, s, 4,
            i == last ? s->mips[i] : s->up_mips[i], s->mips[i - 1], s->up_mips[i - 1], i,
            s->width >> (i - 1), s->height >> (i - 1));
    }

    box_gpu_compute_pass_end(cp);

    WGPUTextureView first = last > 0 ? s->up_mips[0] : s->mips[0];
    ctx->program->glow = temporal
        ? box_gpu_fx_bloom_history(gpu, ctx, s, &desc, &h, first)
        : first;
    ctx->program->u.bloom[0] = u.params[1];
    box_gpu_fx_step_add(ctx->program, BOX_GPU_POST_BLOOM);
done:
    return;
}

/** Check whether the images of a chain in display range can be 8 bits per channel: the target
 * they end in is, sRGB encoded.
 *
 * @param format Format of the target
 * @return Whether they can
 */
static bool box_gpu_fx_ldr_target(
    WGPUTextureFormat format)
{
    return format == WGPUTextureFormat_BGRA8UnormSrgb ||
        format == WGPUTextureFormat_RGBA8UnormSrgb;
}

/** Create an image of a chain: an HDR image, or one in display range with a view that renders
 * and samples it in linear and one that reads its sRGB encoded values.
 *
 * @param gpu The backend
 * @param ft The images, at their render size
 * @param image The image
 */
static void box_gpu_fx_image_create(
    box_gpu_t *gpu,
    box_gpu_fx_target_t *ft,
    box_gpu_fx_image_t image)
{
    bool ldr = image >= BOX_GPU_FX_LDR;
    WGPUTextureFormat view_format = BOX_GPU_FX_LDR_VIEW_FORMAT;
    ft->images[image] = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding |
            (ldr ? WGPUTextureUsage_None : WGPUTextureUsage_CopySrc),
        .dimension = WGPUTextureDimension_2D,
        .size = { (uint32_t)ft->width, (uint32_t)ft->height, 1 },
        .format = ldr ? BOX_GPU_FX_LDR_FORMAT : BOX_GPU_HDR_FORMAT,
        .mipLevelCount = 1,
        .sampleCount = 1,
        .viewFormatCount = ldr ? 1 : 0,
        .viewFormats = ldr ? &view_format : NULL
    });
    if (!ldr) {
        ft->views[image] = wgpuTextureCreateView(ft->images[image], NULL);
        goto done;
    }

    ft->views[image] = wgpuTextureCreateView(ft->images[image], &(WGPUTextureViewDescriptor){
        .format = view_format,
        .dimension = WGPUTextureViewDimension_2D,
        .mipLevelCount = 1,
        .arrayLayerCount = 1,
        .aspect = WGPUTextureAspect_All
    });
    ft->encoded[image] = wgpuTextureCreateView(ft->images[image], NULL);
done:
    return;
}

/** Get the images of a target, the HDR images created or resized to its render size, and mark
 * them as used by the packet. The bind groups the passes of the last packet that used them did
 * not use are released.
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
    if (!result) {
        result = ecs_os_calloc_t(box_gpu_fx_target_t);
        ecs_vec_init_t(NULL, &result->groups, box_gpu_cached_group_t, 0);
        t->effects = result;
    }

    if (result->frame != packet->frame) {
        box_gpu_groups_sweep(&result->groups, result->frame);
        result->frame = packet->frame;
    }

    if (result->images[BOX_GPU_FX_HDR] && result->width == t->desc.render_width &&
        result->height == t->desc.render_height)
    {
        goto done;
    }

    box_gpu_fx_images_release(result);
    result->width = t->desc.render_width;
    result->height = t->desc.render_height;
    box_gpu_fx_image_create(gpu, result, BOX_GPU_FX_HDR);
    box_gpu_fx_image_create(gpu, result, BOX_GPU_FX_HDR_NEXT);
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
    result = fx->current->views[BOX_GPU_FX_HDR];
done:
    return result;
}

WGPUTexture box_gpu_effects_image(
    box_gpu_t *gpu)
{
    box_gpu_effects_t *fx = gpu->effects;

    return fx && fx->current ? fx->current->images[BOX_GPU_FX_HDR] : NULL;
}

/** Add the step of a color grading pass to the steps of a chain, with its strip LUT once the
 * backend has the image.
 *
 * @param gpu The backend
 * @param ctx The chain, whose steps have no grading
 * @param e The pass
 */
static void box_gpu_fx_grading(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e)
{
    box_gpu_fx_program_t *p = ctx->program;
    p->lut = box_gpu_fx_grading_fill(gpu, e, &p->u.grading);
    box_gpu_fx_step_add(p, BOX_GPU_POST_GRADING);
}

/** Add the step of a vignette pass to the steps of a chain.
 *
 * @param ctx The chain, whose steps have no vignette
 * @param e The pass
 */
static void box_gpu_fx_vignette(
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e)
{
    box_gpu_fx_vignette_fill(ctx, e, &ctx->program->u.vignette);
    box_gpu_fx_step_add(ctx->program, BOX_GPU_POST_VIGNETTE);
}

/** Get the kinds of the steps an effect pass adds, 0 for a pass that reads the neighbors of
 * its pixels and writes an image.
 *
 * @param e The pass
 * @return Kind bits of box_gpu_fx_step_kind
 */
static uint32_t box_gpu_fx_effect_kinds(
    const box_render_effect_t *e)
{
    uint32_t result = 0;
    switch (e->kind) {
    case BOX_RENDER_EFFECT_TONEMAP:
        result = box_gpu_fx_step_kind(BOX_GPU_POST_PBR_NEUTRAL) |
            (e->exposure ? box_gpu_fx_step_kind(BOX_GPU_POST_EXPOSURE) : 0);
        break;
    case BOX_RENDER_EFFECT_EXPOSURE:
        result = box_gpu_fx_step_kind(BOX_GPU_POST_EXPOSURE);
        break;
    case BOX_RENDER_EFFECT_BLOOM:
        result = box_gpu_fx_step_kind(BOX_GPU_POST_BLOOM);
        break;
    case BOX_RENDER_EFFECT_FOG:
        result = box_gpu_fx_step_kind(BOX_GPU_POST_FOG);
        break;
    case BOX_RENDER_EFFECT_GRADING:
        result = box_gpu_fx_step_kind(BOX_GPU_POST_GRADING);
        break;
    case BOX_RENDER_EFFECT_VIGNETTE:
        result = box_gpu_fx_step_kind(BOX_GPU_POST_VIGNETTE);
        break;
    default:
        break;
    }

    return result;
}

/** Add the steps of a pointwise effect pass to the steps of a chain.
 *
 * @param gpu The backend
 * @param ctx The chain, whose steps have none of the kinds of the pass, and none at all before
 * a bloom
 * @param e The pass
 */
static void box_gpu_fx_steps(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e)
{
    switch (e->kind) {
    case BOX_RENDER_EFFECT_TONEMAP:
    case BOX_RENDER_EFFECT_EXPOSURE:
        box_gpu_fx_tonemap(gpu, ctx, e);
        break;
    case BOX_RENDER_EFFECT_BLOOM:
        box_gpu_fx_bloom(gpu, ctx, e);
        break;
    case BOX_RENDER_EFFECT_FOG:
        box_gpu_fx_fog(gpu, ctx, e);
        break;
    case BOX_RENDER_EFFECT_GRADING:
        box_gpu_fx_grading(gpu, ctx, e);
        break;
    case BOX_RENDER_EFFECT_VIGNETTE:
        box_gpu_fx_vignette(ctx, e);
        break;
    default:
        break;
    }
}

/** Record a pass that reads the neighbors of its pixels.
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
    case BOX_RENDER_EFFECT_SMAA:
        result = box_gpu_fx_smaa(gpu, ctx, e);
        break;
    case BOX_RENDER_EFFECT_FXAA:
        result = box_gpu_fx_fxaa(gpu, ctx, e);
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

/** The images a chain reads and writes as it runs */
typedef struct box_gpu_fx_run_t {
    box_gpu_fx_ctx_t ctx;           /**< The chain */
    box_gpu_fx_image_t image;       /**< The image so far */
    bool display;                   /**< The chain tone mapped, so its images after the steps are
                                     *   in display range */
    bool ldr;                       /**< Images in display range are 8 bits per channel */
    WGPUTextureView color;          /**< The target */
    box_gpu_fx_blend_t final;       /**< How the last pass writes the target */
} box_gpu_fx_run_t;

/** Point a chain at the image it reads, and at the next image or the target it writes.
 *
 * @param gpu The backend
 * @param r The chain
 * @param last Whether it writes the target
 * @param ldr Whether the image it writes is one in display range of 8 bits per channel
 * @return The image it writes, BOX_GPU_FX_IMAGES for the target
 */
static box_gpu_fx_image_t box_gpu_fx_output(
    box_gpu_t *gpu,
    box_gpu_fx_run_t *r,
    bool last,
    bool ldr)
{
    box_gpu_fx_ctx_t *ctx = &r->ctx;
    box_gpu_fx_target_t *ft = ctx->ft;
    box_gpu_fx_image_t result = BOX_GPU_FX_IMAGES;
    ctx->input = ft->views[r->image];
    ctx->input_encoded = ft->encoded[r->image];
    if (last) {
        ctx->output = r->color;
        ctx->format = ctx->t->format;
        ctx->blend = r->final;
        goto done;
    }

    box_gpu_fx_image_t first = ldr ? BOX_GPU_FX_LDR : BOX_GPU_FX_HDR;
    result = r->image == first ? (box_gpu_fx_image_t)(first + 1) : first;
    if (!ft->images[result]) {
        box_gpu_fx_image_create(gpu, ft, result);
    }

    ctx->output = ft->views[result];
    ctx->format = ldr ? BOX_GPU_FX_LDR_VIEW_FORMAT : BOX_GPU_HDR_FORMAT;
    ctx->blend = BOX_GPU_FX_REPLACE;
done:
    return result;
}

/** Resolve the steps of a chain into its next image, or into the target.
 *
 * @param gpu The backend
 * @param r The chain
 * @param last Whether it writes the target
 */
static void box_gpu_fx_resolve_into(
    box_gpu_t *gpu,
    box_gpu_fx_run_t *r,
    bool last)
{
    box_gpu_fx_image_t next = box_gpu_fx_output(gpu, r, last, r->display && r->ldr);
    if (box_gpu_fx_resolve(gpu, &r->ctx) && next != BOX_GPU_FX_IMAGES) {
        r->image = next;
    }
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
    box_gpu_fx_program_t program = {0};
    int32_t i;
    bool written = false;
    if (!ft) {
        goto done;
    }

    box_gpu_fx_run_t r = {
        .ctx = {
            .t = t,
            .ft = ft,
            .state = box_gpu_view_state(gpu, t, v),
            .encoder = encoder,
            .packet = packet,
            .v = v,
            .view_offset = (uint64_t)slot * BOX_GPU_VIEW_STRIDE,
            .program = &program
        },
        .image = BOX_GPU_FX_HDR,
        .ldr = box_gpu_fx_ldr_target(t->format),
        .color = color,
        .final = v->clear.enabled ? BOX_GPU_FX_REPLACE : BOX_GPU_FX_OVER
    };
    for (i = 0; i < v->effect_count; i ++) {
        const box_render_effect_t *e = ecs_vec_get_t(
            &packet->effects, box_render_effect_t, v->effect_first + i);
        bool last = i == v->effect_count - 1;
        uint32_t kinds = box_gpu_fx_effect_kinds(e);
        if (!i && e->kind == BOX_RENDER_EFFECT_FOG && box_gpu_fog_volumes_height_fog(gpu, t, v)) {
            continue;
        }

        bool reads = !kinds || e->kind == BOX_RENDER_EFFECT_BLOOM;
        if ((reads && program.count) || (program.kinds & kinds)) {
            box_gpu_fx_resolve_into(gpu, &r, false);
        }

        if (kinds) {
            r.ctx.input = ft->views[r.image];
            r.ctx.input_encoded = ft->encoded[r.image];
            box_gpu_fx_steps(gpu, &r.ctx, e);

            r.display |= e->kind == BOX_RENDER_EFFECT_TONEMAP;
            continue;
        }

        bool ldr = r.image >= BOX_GPU_FX_LDR;
        box_gpu_fx_image_t next = box_gpu_fx_output(gpu, &r, last, ldr);
        if (box_gpu_fx_effect(gpu, &r.ctx, e)) {
            written = last;
            r.image = last ? r.image : next;
        }
    }

    if (!written) {
        box_gpu_fx_resolve_into(gpu, &r, true);
    }

    fx->current = NULL;
done:
    return;
}

#endif
