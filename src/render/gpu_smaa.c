/**
 * @file render/gpu_smaa.c
 * @brief The SMAA passes of the effect chains and the precomputed area and search textures of
 * SMAA, from the data of the reference.
 *
 * A compute pass searches and writes the blending weights of the pixels with edges alone, and
 * the blend reads the weights of the pixels whose edges say they have some. The edge pass reads
 * an image in display range sRGB encoded, the blend pass in linear.
 *
 * The data is the reference's AreaTex.h and SearchTex.h, vendored unchanged in src/render/smaa
 * (MIT, see its LICENSE). Rows are uploaded in the order the headers store them.
 */

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

#include "smaa/AreaTex.inc"
#include "smaa/SearchTex.inc"
#include "gpu_effects.h"

_Static_assert(sizeof(areaTexBytes) == AREATEX_SIZE, "AreaTex.inc must hold the whole image");
_Static_assert(sizeof(searchTexBytes) == SEARCHTEX_SIZE, "SearchTex.inc must hold the whole image");

/** Create a 2D texture that passes sample, filled with rows of texels.
 *
 * @param gpu The backend
 * @param width Width in texels
 * @param height Height in texels
 * @param pitch Bytes of a row
 * @param format Color format
 * @param bytes The rows, top first
 * @return The texture
 */
static WGPUTexture box_gpu_smaa_upload(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height,
    uint32_t pitch,
    WGPUTextureFormat format,
    const unsigned char *bytes)
{
    WGPUTextureDescriptor desc = {
        .usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst,
        .dimension = WGPUTextureDimension_2D,
        .size = { width, height, 1 },
        .format = format,
        .mipLevelCount = 1,
        .sampleCount = 1
    };
    WGPUTexture result = wgpuDeviceCreateTexture(gpu->device, &desc);
    WGPUTexelCopyTextureInfo dst = { .texture = result, .aspect = WGPUTextureAspect_All };
    WGPUTexelCopyBufferLayout layout = { .bytesPerRow = pitch, .rowsPerImage = height };
    WGPUExtent3D extent = { width, height, 1 };
    box_gpu_queue_write_texture(gpu->queue, &dst, bytes, (size_t)pitch * height, &layout, &extent);

    return result;
}

/** Create the area texture of SMAA from the data of the reference: 160 x 560 RG8Unorm.
 *
 * @param gpu The backend
 * @return The texture, released by the caller
 */
static WGPUTexture box_gpu_smaa_area(
    box_gpu_t *gpu)
{
    return box_gpu_smaa_upload(gpu, AREATEX_WIDTH, AREATEX_HEIGHT, AREATEX_PITCH,
        WGPUTextureFormat_RG8Unorm, areaTexBytes);
}

/** Create the search texture of SMAA from the data of the reference: 64 x 16 R8Unorm.
 *
 * @param gpu The backend
 * @return The texture, released by the caller
 */
static WGPUTexture box_gpu_smaa_search(
    box_gpu_t *gpu)
{
    return box_gpu_smaa_upload(gpu, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, SEARCHTEX_PITCH,
        WGPUTextureFormat_R8Unorm, searchTexBytes);
}

/** Create the area and search textures of the device and the edge and weight images
 * of the target when they do not exist yet.
 *
 * @param gpu The backend
 * @param ft The images of the target, at its render size
 */
static void box_gpu_smaa_images(
    box_gpu_t *gpu,
    box_gpu_fx_target_t *ft)
{
    box_gpu_effects_t *fx = gpu->effects;
    uint32_t w = (uint32_t)ft->width, h = (uint32_t)ft->height;
    if (!fx->smaa_area) {
        fx->smaa_area = box_gpu_smaa_area(gpu);
        fx->smaa_area_view = wgpuTextureCreateView(fx->smaa_area, NULL);
        fx->smaa_search = box_gpu_smaa_search(gpu);
        fx->smaa_search_view = wgpuTextureCreateView(fx->smaa_search, NULL);
    }

    if (!ft->smaa_edges) {
        ft->smaa_edges = box_gpu_fx_texture(gpu, w, h, BOX_GPU_SMAA_EDGES_FORMAT, 1);
        ft->smaa_edges_view = wgpuTextureCreateView(ft->smaa_edges, NULL);
        ft->smaa_weights = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
            .usage = WGPUTextureUsage_StorageBinding | WGPUTextureUsage_TextureBinding,
            .dimension = WGPUTextureDimension_2D,
            .size = { w ? w : 1, h ? h : 1, 1 },
            .format = BOX_GPU_SMAA_WEIGHTS_FORMAT,
            .mipLevelCount = 1,
            .sampleCount = 1
        });
        ft->smaa_weights_view = wgpuTextureCreateView(ft->smaa_weights, NULL);
    }
}

/** Search the blending weights of the pixels with edges in a compute pass.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param s The state of the SMAA, with its uniforms
 * @return Whether the pipeline exists
 */
static bool box_gpu_smaa_weights(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_gpu_fx_state_t *s)
{
    box_gpu_effects_t *fx = gpu->effects;
    box_gpu_fx_target_t *ft = ctx->ft;
    uint32_t w = (uint32_t)(ft->width > 0 ? ft->width : 1);
    uint32_t h = (uint32_t)(ft->height > 0 ? ft->height : 1);
    box_gpu_compute_entry_t entry = { fx->smaa_pipeline_layout, "weights" };
    bool result = box_gpu_compute_set_update(gpu, &fx->smaa, BOX_RENDER_SHADER_SMAA, &entry, 1);
    if (!result) {
        goto done;
    }

    WGPUBindGroupEntry entries[6] = {
        { .binding = 1, .sampler = gpu->sampler },
        { .binding = 2, .buffer = s->uniforms, .size = BOX_GPU_FX_UNIFORMS },
        { .binding = 3, .textureView = ft->smaa_edges_view },
        { .binding = 4, .textureView = fx->smaa_area_view },
        { .binding = 5, .textureView = fx->smaa_search_view },
        { .binding = 7, .textureView = ft->smaa_weights_view }
    };
    WGPUBindGroup group = box_gpu_group_find(gpu, &ft->groups, ctx->packet->frame,
        fx->smaa_layout, entries, 6);
    WGPUComputePassEncoder cp = box_gpu_compute_pass(gpu, ctx->encoder, NULL, "smaa weights");
    box_gpu_compute_bind_pipeline(cp, box_gpu_compute_set_pipeline(&fx->smaa, 0));
    box_gpu_compute_bind_group(cp, 0, group, 0, NULL);
    box_gpu_compute_dispatch(cp, (w + BOX_GPU_SMAA_GROUP - 1) / BOX_GPU_SMAA_GROUP,
        (h + BOX_GPU_SMAA_GROUP - 1) / BOX_GPU_SMAA_GROUP, 1);
    box_gpu_compute_pass_end(cp);
done:
    return result;
}

bool box_gpu_fx_smaa(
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
            (float)a->max_search_steps_diag, (float)a->corner_rounding / 100.0f },
        .encoded = { ctx->input_encoded ? 1.0f : 0.0f }
    };
    bool result = false;
    box_gpu_fx_uniforms(gpu, s, &u, sizeof(u));
    box_gpu_smaa_images(gpu, ft);
    WGPUBindGroupEntry entries[4] = {
        { .binding = 3, .textureView = gpu->effects->placeholder_view },
        { .binding = 4, .textureView = gpu->effects->smaa_area_view },
        { .binding = 5, .textureView = gpu->effects->smaa_search_view },
        { .binding = 6, .textureView = ft->smaa_weights_view }
    };
    box_gpu_fx_pass_t pass = {
        .shader = BOX_RENDER_SHADER_SMAA,
        .vertex = "edges_vs",
        .entry = "edges",
        .input = ctx->input_encoded ? ctx->input_encoded : ctx->input,
        .uniforms = s->uniforms,
        .entries = entries,
        .entry_count = 4,
        .output = ft->smaa_edges_view,
        .format = BOX_GPU_SMAA_EDGES_FORMAT,
        .blend = BOX_GPU_FX_REPLACE
    };
    if (!box_gpu_fx_draw(gpu, ctx, &pass) || !box_gpu_smaa_weights(gpu, ctx, s)) {
        goto done;
    }

    entries[0].textureView = ft->smaa_edges_view;
    pass.vertex = NULL;
    pass.entry = "blend";
    pass.input = ctx->input;
    pass.output = ctx->output;
    pass.format = ctx->format;
    pass.blend = ctx->blend;
    result = box_gpu_fx_draw(gpu, ctx, &pass);
done:
    return result;
}

#endif
