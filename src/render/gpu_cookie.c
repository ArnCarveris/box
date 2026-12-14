/**
 * @file render/gpu_cookie.c
 * @brief The baked cookie of the clouds of a CloudLayer (etc/shaders/cloud_cookie.wgsl).
 *
 * The optical depth of the clouds over a window of the layer that follows the camera, read by
 * every lit pixel with one filtered tap. The window repeats, so a move draws only the strips of
 * texels it enters and the mips above them; the clouds move as one, so the rest stays valid.
 *
 * Its texels are those of the shape, halved until it reaches as far as the view sees; it divides
 * the 32 repeats of the shape over which the weather of the clouds repeats.
 */

#include "gpu.h"
#include "gpu_light.h"
#include "gpu_texture.h"

#ifdef BOX_RENDER_WGPU

/** Texels along an edge of the window, 2 to the power of BOX_GPU_COOKIE_MIPS minus one */
#define BOX_GPU_COOKIE_EDGE (1 << (BOX_GPU_COOKIE_MIPS - 1))

/** Texels the start of the window snaps to, so it moves by strips whose mips the levels to
 * BOX_GPU_COOKIE_STEP texels keep aligned */
#define BOX_GPU_COOKIE_STEP (64)

/** Format of the window: the share of the optical depth of the highest clouds */
#define BOX_GPU_COOKIE_FORMAT WGPUTextureFormat_R16Float

/** Uniforms of the bake, the CloudCookie of etc/shaders/cloud_cookie.wgsl */
typedef struct box_gpu_cookie_uniforms_t {
    float shape[4];                 /**< Threshold, softness, texels per repeat of the shape */
    int32_t window[4];              /**< Texel of the layer the window starts at, texels along
                                     *   an edge of the window */
} box_gpu_cookie_uniforms_t;

/** A region of a level a pass draws, repeating over the level */
typedef struct box_gpu_cookie_region_t {
    int32_t x;                      /**< First texel across */
    int32_t y;                      /**< First texel down */
    int32_t width;                  /**< Texels across */
    int32_t height;                 /**< Texels down */
} box_gpu_cookie_region_t;

void box_gpu_cookie_init(
    box_gpu_t *gpu)
{
    WGPUShaderStage frag = WGPUShaderStage_Fragment;
    WGPUBindGroupLayoutEntry bake[3] = {
        box_gpu_entry_uniform(0, frag, sizeof(box_gpu_cookie_uniforms_t)),
        box_gpu_entry_texture(1, frag, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D),
        box_gpu_entry_sampler(2, frag, WGPUSamplerBindingType_Filtering)
    };
    WGPUBindGroupLayoutEntry mip[1] = {
        box_gpu_entry_texture(3, frag, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D)
    };
    box_gpu_cookies_t *c = ecs_os_calloc_t(box_gpu_cookies_t);
    gpu->cookies = c;
    c->bake_layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 3, .entries = bake });
    c->mip_layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 1, .entries = mip });
    c->bake_pipeline_layout = box_gpu_pipeline_layout1(gpu, c->bake_layout);
    c->mip_pipeline_layout = box_gpu_pipeline_layout1(gpu, c->mip_layout);
}

/** Release the window of the cloud cookie and its views and groups.
 *
 * @param c The cookie state
 */
static void box_gpu_cookie_release(
    box_gpu_cookies_t *c)
{
    int32_t m;
    box_gpu_group_release(&c->bake_group);
    for (m = 0; m < BOX_GPU_COOKIE_MIPS; m ++) {
        box_gpu_group_release(&c->mip_groups[m]);
        BOX_GPU_RELEASE(c->levels[m], wgpuTextureViewRelease);
    }

    box_gpu_texture_release(&c->texture, &c->view);
    c->baked = false;
}

void box_gpu_cookie_fini(
    box_gpu_t *gpu)
{
    box_gpu_cookies_t *c = gpu->cookies;
    if (!c) {
        goto done;
    }

    box_gpu_cookie_release(c);
    box_gpu_render_stage_release(&c->bake_stage);
    box_gpu_render_stage_release(&c->mip_stage);
    BOX_GPU_RELEASE(c->uniforms, wgpuBufferRelease);
    BOX_GPU_RELEASE(c->bake_pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(c->mip_pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(c->bake_layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(c->mip_layout, wgpuBindGroupLayoutRelease);
    ecs_os_free(c);
    gpu->cookies = NULL;
done:
    return;
}

/** Create the window, its views and the uniforms of its bake when they do not exist.
 *
 * @param gpu The backend
 * @param c The cookie state
 */
static void box_gpu_cookie_create(
    box_gpu_t *gpu,
    box_gpu_cookies_t *c)
{
    int32_t m;
    if (c->texture) {
        goto done;
    }

    c->texture = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
        .dimension = WGPUTextureDimension_2D,
        .size = { BOX_GPU_COOKIE_EDGE, BOX_GPU_COOKIE_EDGE, 1 },
        .format = BOX_GPU_COOKIE_FORMAT,
        .mipLevelCount = BOX_GPU_COOKIE_MIPS,
        .sampleCount = 1
    });
    c->view = wgpuTextureCreateView(c->texture, NULL);
    for (m = 0; m < BOX_GPU_COOKIE_MIPS; m ++) {
        c->levels[m] = wgpuTextureCreateView(c->texture, &(WGPUTextureViewDescriptor){
            .format = BOX_GPU_COOKIE_FORMAT,
            .dimension = WGPUTextureViewDimension_2D,
            .baseMipLevel = (uint32_t)m,
            .mipLevelCount = 1,
            .baseArrayLayer = 0,
            .arrayLayerCount = 1,
            .aspect = WGPUTextureAspect_All
        });
    }

    if (!c->uniforms) {
        c->uniforms = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
            .size = sizeof(box_gpu_cookie_uniforms_t)
        });
    }

done:
    return;
}

/** Get whether the pipelines of the cloud cookie exist, made again when the shader was
 * recompiled.
 *
 * @param gpu The backend
 * @param c The cookie state
 * @return Whether both exist
 */
static bool box_gpu_cookie_pipelines(
    box_gpu_t *gpu,
    box_gpu_cookies_t *c)
{
    box_gpu_pass_desc_t desc = {
        .shader = BOX_RENDER_SHADER_CLOUD_COOKIE,
        .layout = c->bake_pipeline_layout,
        .fragment = "bake",
        .format = BOX_GPU_COOKIE_FORMAT
    };
    bool result = box_gpu_render_stage(gpu, &c->bake_stage, &desc) != NULL;
    desc.layout = c->mip_pipeline_layout;
    desc.fragment = "mip";

    return box_gpu_render_stage(gpu, &c->mip_stage, &desc) != NULL && result;
}

/** Get the view whose camera the window follows in a frame: the first view of the target that
 * reads the cookie of clouds.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param frame The target of the frame
 * @return The view, NULL for none
 */
static const box_render_view_t* box_gpu_cookie_anchor(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_target_t *frame)
{
    const box_render_view_t *result = NULL;
    int32_t i, count = ecs_vec_count(&packet->views);
    for (i = 0; i < count && !result; i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&packet->views, box_render_view_t, i);
        const box_render_view_cookie_t *k = &v->lights.cookie;
        if (box_render_target_has_view(frame, v) && v->lights.enabled &&
            v->lights.directional && k->texture && k->projection == BOX_RENDER_COOKIE_CLOUDS &&
            (v->features & BOX_RENDER_FEATURE_COOKIES) && box_gpu_texture_cookie(gpu, k->texture))
        {
            result = v;
        }
    }

    return result;
}

/** Get the texels per repeat of the shape the window holds for a view: the texel density of the
 * shape, a power of two at most its width, halved while the window does not reach as far as the
 * view sees through the projection of the light, down to a window over the 32 repeats.
 *
 * @param v The view
 * @param width Width of the shape
 * @param size World units of a repeat of the shape
 * @return The texels per repeat
 */
static int32_t box_gpu_cookie_rate(
    const box_render_view_t *v,
    uint32_t width,
    double size)
{
    const float *l = v->lights.sun;
    double slope = l[1] > 0 ? sqrt((double)(l[0] * l[0] + l[2] * l[2])) / (double)l[1] : 0;
    double far = v->camera_data.ortho
        ? (double)v->camera_data.ortho_height + (double)v->camera_data.far_
        : (double)v->camera_data.far_;
    int32_t least = BOX_GPU_COOKIE_EDGE / BOX_RENDER_CLOUD_WEATHER_TILES;
    int32_t result = least;
    while ((uint32_t)result * 2 <= width) {
        result *= 2;
    }

    while (result > least && (far <= 0 ||
        (double)BOX_GPU_COOKIE_EDGE * 0.5 / result * size < far * (1.0 + slope)))
    {
        result /= 2;
    }

    return result;
}

/** Get the texel of the layer the window starts at for a view: the plane point of its camera,
 * less half the window, snapped to BOX_GPU_COOKIE_STEP and wrapped to the repeat of the clouds.
 *
 * @param v The view
 * @param rate Texels per repeat of the shape
 * @param out Receives the texel across and down
 */
static void box_gpu_cookie_start(
    const box_render_view_t *v,
    int32_t rate,
    int64_t *out)
{
    const box_render_view_cookie_t *k = &v->lights.cookie;
    const float *l = v->lights.sun;
    const float *cam = v->camera_transform[3];
    double size = 1.0 / (double)k->inv_size;
    int64_t period = (int64_t)rate * BOX_RENDER_CLOUD_WEATHER_TILES;
    int32_t i;
    for (i = 0; i < 2; i ++) {
        double plane = (double)cam[i * 2];
        if (l[1] > 0) {
            plane += (double)l[i * 2] / (double)l[1] * ((double)k->height - (double)cam[1]);
        }

        double coord = (plane + (double)k->offset[i]) / size + (double)k->tile[i];
        int64_t texel = (int64_t)floor(coord * rate) - BOX_GPU_COOKIE_EDGE / 2;
        int64_t snapped = (int64_t)floor((double)texel / BOX_GPU_COOKIE_STEP) *
            BOX_GPU_COOKIE_STEP;
        out[i] = ((snapped % period) + period) % period;
    }
}

/** Record the draws of a region of a level, split where it wraps over the level.
 *
 * @param rp The render pass
 * @param r The region
 * @param edge Texels along an edge of the level
 */
static void box_gpu_cookie_draw(
    WGPURenderPassEncoder rp,
    const box_gpu_cookie_region_t *r,
    int32_t edge)
{
    int32_t x[2][2], y[2][2], xs = 1, ys = 1, i, j;
    x[0][0] = r->x;
    x[0][1] = glm_min(r->x + r->width, edge);
    y[0][0] = r->y;
    y[0][1] = glm_min(r->y + r->height, edge);
    if (r->x + r->width > edge) {
        x[1][0] = 0;
        x[1][1] = r->x + r->width - edge;
        xs = 2;
    }

    if (r->y + r->height > edge) {
        y[1][0] = 0;
        y[1][1] = r->y + r->height - edge;
        ys = 2;
    }

    for (i = 0; i < xs; i ++) {
        for (j = 0; j < ys; j ++) {
            wgpuRenderPassEncoderSetScissorRect(rp, (uint32_t)x[i][0], (uint32_t)y[j][0],
                (uint32_t)(x[i][1] - x[i][0]), (uint32_t)(y[j][1] - y[j][0]));
            box_gpu_pass_draw(rp, 3, 1, 0, 0);
        }
    }
}

/** Record a pass that draws regions of a level.
 *
 * @param gpu The backend
 * @param c The cookie state
 * @param encoder The encoder
 * @param m The level
 * @param pipeline The pipeline
 * @param group The group
 * @param regions The regions of the level
 * @param count Regions
 */
static void box_gpu_cookie_pass(
    box_gpu_t *gpu,
    box_gpu_cookies_t *c,
    WGPUCommandEncoder encoder,
    int32_t m,
    WGPURenderPipeline pipeline,
    WGPUBindGroup group,
    const box_gpu_cookie_region_t *regions,
    int32_t count)
{
    WGPURenderPassColorAttachment attachment = {
        .view = c->levels[m],
        .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
        .loadOp = WGPULoadOp_Load,
        .storeOp = WGPUStoreOp_Store
    };
    WGPURenderPassEncoder rp = box_gpu_render_pass(gpu, encoder,
        &(WGPURenderPassDescriptor){
            .colorAttachmentCount = 1,
            .colorAttachments = &attachment
        }, "cloud cookie");
    int32_t i;
    box_gpu_pass_bind_pipeline(rp, pipeline);
    box_gpu_pass_bind_group(rp, 0, group, 0, NULL);
    for (i = 0; i < count; i ++) {
        box_gpu_cookie_draw(rp, &regions[i], BOX_GPU_COOKIE_EDGE >> m);
    }

    wgpuRenderPassEncoderEnd(rp);
    wgpuRenderPassEncoderRelease(rp);
}

/** Record the bake of regions of the first level of the window and the mips above them.
 *
 * @param gpu The backend
 * @param c The cookie state
 * @param encoder The encoder
 * @param source View of the shape
 * @param regions The regions of the first level
 * @param count Regions
 */
static void box_gpu_cookie_bake(
    box_gpu_t *gpu,
    box_gpu_cookies_t *c,
    WGPUCommandEncoder encoder,
    WGPUTextureView source,
    const box_gpu_cookie_region_t *regions,
    int32_t count)
{
    box_gpu_cookie_uniforms_t u = {
        .shape = { c->threshold, c->softness, (float)c->rate, 0 },
        .window = { (int32_t)c->start[0], (int32_t)c->start[1], BOX_GPU_COOKIE_EDGE, 0 }
    };
    WGPUBindGroupEntry bake[3] = {
        { .binding = 0, .buffer = c->uniforms, .size = sizeof(box_gpu_cookie_uniforms_t) },
        { .binding = 1, .textureView = source },
        { .binding = 2, .sampler = box_gpu_texture_sampler(gpu, WrapRepeat, 1) }
    };
    box_gpu_cookie_region_t levels[2];
    int32_t i, m;
    box_gpu_queue_write_buffer(gpu->queue, c->uniforms, 0, &u, sizeof(u));
    box_gpu_cookie_pass(gpu, c, encoder, 0, box_gpu_pipeline_render(c->bake_stage.current),
        box_gpu_group_get(gpu, &c->bake_group, c->bake_layout, bake, 3), regions, count);
    for (m = 1; m < BOX_GPU_COOKIE_MIPS; m ++) {
        int32_t edge = BOX_GPU_COOKIE_EDGE >> m;
        int32_t round = (1 << m) - 1;
        WGPUBindGroupEntry mip[1] = {
            { .binding = 3, .textureView = c->levels[m - 1] }
        };
        for (i = 0; i < count; i ++) {
            const box_gpu_cookie_region_t *r = &regions[i];
            levels[i] = (box_gpu_cookie_region_t){
                .x = r->x >> m,
                .y = r->y >> m,
                .width = glm_min(((r->x + r->width + round) >> m) - (r->x >> m), edge),
                .height = glm_min(((r->y + r->height + round) >> m) - (r->y >> m), edge)
            };
        }

        box_gpu_cookie_pass(gpu, c, encoder, m, box_gpu_pipeline_render(c->mip_stage.current),
            box_gpu_group_get(gpu, &c->mip_groups[m], c->mip_layout, mip, 1), levels, count);
    }
}

/** Get the regions of the first level a move of the window enters: a strip of columns across
 * and one of rows down, the whole level for a move past the window.
 *
 * @param from Start of the window it moves from
 * @param to Start of the window it moves to
 * @param period Texels the clouds repeat over
 * @param out Receives the regions
 * @return Regions
 */
static int32_t box_gpu_cookie_moved(
    const int64_t *from,
    const int64_t *to,
    int64_t period,
    box_gpu_cookie_region_t *out)
{
    int64_t delta[2];
    int32_t i, result = 0;
    for (i = 0; i < 2; i ++) {
        delta[i] = ((to[i] - from[i]) % period + period + period / 2) % period - period / 2;
        if (delta[i] <= -BOX_GPU_COOKIE_EDGE || delta[i] >= BOX_GPU_COOKIE_EDGE) {
            out[0] = (box_gpu_cookie_region_t){ 0, 0, BOX_GPU_COOKIE_EDGE, BOX_GPU_COOKIE_EDGE };
            result = 1;
            goto done;
        }
    }

    for (i = 0; i < 2; i ++) {
        if (!delta[i]) {
            continue;
        }

        int64_t first = delta[i] > 0 ? from[i] + BOX_GPU_COOKIE_EDGE : to[i];
        int32_t at = (int32_t)(first % BOX_GPU_COOKIE_EDGE);
        int32_t span = (int32_t)(delta[i] > 0 ? delta[i] : -delta[i]);
        out[result ++] = i == 0
            ? (box_gpu_cookie_region_t){ at, 0, span, BOX_GPU_COOKIE_EDGE }
            : (box_gpu_cookie_region_t){ 0, at, BOX_GPU_COOKIE_EDGE, span };
    }

done:
    return result;
}

void box_gpu_cookie_update(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_target_t *frame,
    WGPUCommandEncoder encoder)
{
    box_gpu_cookies_t *c = gpu->cookies;
    const box_render_view_t *v = box_gpu_cookie_anchor(gpu, packet, frame);
    const box_render_view_cookie_t *k = v ? &v->lights.cookie : NULL;
    const box_gpu_texture_t *tex = k ? box_gpu_texture_get(gpu, k->texture) : NULL;
    box_gpu_cookie_region_t regions[2];
    int64_t start[2];
    int32_t count = 0;
    if (c->baked && c->frame == packet->frame) {
        goto done;
    }

    c->frame = packet->frame;
    c->active = false;
    if (!tex || !tex->width || !box_gpu_cookie_pipelines(gpu, c)) {
        goto done;
    }

    double size = 1.0 / (double)k->inv_size;
    uint32_t serial = box_gpu_texture_serial(gpu, k->texture);
    int32_t rate = box_gpu_cookie_rate(v, tex->width, size);
    box_gpu_cookie_start(v, rate, start);
    box_gpu_cookie_create(gpu, c);
    if (!c->baked || c->serial != serial || c->rate != rate ||
        c->threshold != k->threshold || c->softness != k->softness)
    {
        regions[0] = (box_gpu_cookie_region_t){ 0, 0, BOX_GPU_COOKIE_EDGE, BOX_GPU_COOKIE_EDGE };
        count = 1;
    } else if (start[0] != c->start[0] || start[1] != c->start[1]) {
        count = box_gpu_cookie_moved(c->start, start,
            (int64_t)rate * BOX_RENDER_CLOUD_WEATHER_TILES, regions);
    }

    c->serial = serial;
    c->rate = rate;
    c->threshold = k->threshold;
    c->softness = k->softness;
    c->start[0] = start[0];
    c->start[1] = start[1];
    c->extent = size * BOX_GPU_COOKIE_EDGE / rate;
    if (count) {
        box_gpu_cookie_bake(gpu, c, encoder, box_gpu_texture_cookie(gpu, k->texture),
            regions, count);
    }

    c->baked = true;
    c->active = true;
done:
    return;
}

#endif
