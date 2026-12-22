/**
 * @file render/gpu_cookie.c
 * @brief The baked cookie of the clouds of a CloudLayer (etc/shaders/cloud_cookie.wgsl).
 *
 * The optical depth of the clouds over windows of the layer, read by every lit pixel with one
 * filtered tap. Each view reads a set of windows that holds what its camera and its planar
 * reflections see below the clouds through the light; views whose windows coincide share it.
 *
 * One window at the texels of the shape, else windows each holding what the view sees up to a
 * depth, at halved texels, down to one that holds all of the clouds, read finest first. A
 * window repeats, so a move bakes only the strips of texels it enters and the mips above them.
 */

#include "gpu.h"
#include "gpu_light.h"
#include "gpu_texture.h"

#ifdef BOX_RENDER_WGPU

/** Texels along an edge of a window, 2 to the power of BOX_GPU_COOKIE_MIPS minus one */
#define BOX_GPU_COOKIE_EDGE (1 << (BOX_GPU_COOKIE_MIPS - 1))

/** Texels the start of a window snaps to, so it moves by strips whose mips the levels to
 * BOX_GPU_COOKIE_STEP texels keep aligned */
#define BOX_GPU_COOKIE_STEP (64)

/** Texels a window holds around what its views see, which the filter of a pixel reads, the
 * COOKIE_WINDOW_MARGIN of cookie.wgsl */
#define BOX_GPU_COOKIE_MARGIN (32)

/** Share of a window what a view sees up to the depth of a window that is not the last fills,
 * so it moves only after the view moved by part of it */
#define BOX_GPU_COOKIE_FILL (0.75)

/** Halvings of the depth a window that is not the last holds what a view sees up to */
#define BOX_GPU_COOKIE_SEARCH (32)

/** Bytes between the uniforms of two windows, the uniform offset alignment of WebGPU */
#define BOX_GPU_COOKIE_STRIDE (256)

/** Packets a set or a reader no view read is kept */
#define BOX_GPU_COOKIE_KEEP (60)

/** Format of a window: the share of the optical depth of the highest clouds */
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

/** What a view sees of the clouds through the light, in repeats of the shape */
typedef struct box_gpu_cookie_bounds_t {
    double lo[2];                   /**< Least coordinate */
    double hi[2];                   /**< Greatest coordinate */
    bool any;                       /**< It holds a point */
} box_gpu_cookie_bounds_t;

/** The windows a view needs */
typedef struct box_gpu_cookie_need_t {
    uint32_t shape;                 /**< Handle of the shape */
    uint32_t serial;                /**< Serial of its image */
    float threshold;                /**< Threshold of the clouds */
    float softness;                 /**< Softness of the clouds */
    int32_t count;                  /**< Windows */
    int32_t rate[BOX_GPU_COOKIE_LEVELS]; /**< Texels per repeat of each */
    int64_t lo[BOX_GPU_COOKIE_LEVELS][2]; /**< First texel of the layer each must hold */
    int64_t hi[BOX_GPU_COOKIE_LEVELS][2]; /**< Last texel of the layer each must hold */
} box_gpu_cookie_need_t;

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

/** Release the texture of a set and its views and groups, which frees it.
 *
 * @param s The set
 */
static void box_gpu_cookie_release(
    box_gpu_cookie_set_t *s)
{
    int32_t i, m;
    for (i = 0; i < BOX_GPU_COOKIE_LEVELS; i ++) {
        box_gpu_group_release(&s->bake_groups[i]);
        for (m = 0; m < BOX_GPU_COOKIE_MIPS; m ++) {
            box_gpu_group_release(&s->mip_groups[i][m]);
            BOX_GPU_RELEASE(s->levels[i][m], wgpuTextureViewRelease);
        }

        s->windows[i].rate = 0;
    }

    box_gpu_texture_release(&s->texture, &s->view);
    s->layers = 0;
    s->count = 0;
    s->owner = 0;
}

void box_gpu_cookie_fini(
    box_gpu_t *gpu)
{
    box_gpu_cookies_t *c = gpu->cookies;
    int32_t i;
    if (!c) {
        goto done;
    }

    for (i = 0; i < BOX_GPU_COOKIE_SETS; i ++) {
        box_gpu_cookie_release(&c->sets[i]);
    }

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

/** Give a set a texture of at least a number of layers, made again with all its windows to bake
 * when it has fewer.
 *
 * @param gpu The backend
 * @param s The set
 * @param layers The layers
 */
static void box_gpu_cookie_create(
    box_gpu_t *gpu,
    box_gpu_cookie_set_t *s,
    int32_t layers)
{
    int32_t i, m;
    if (s->texture && s->layers >= layers) {
        goto done;
    }

    box_gpu_cookie_release(s);
    s->layers = layers;
    s->texture = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
        .dimension = WGPUTextureDimension_2D,
        .size = { BOX_GPU_COOKIE_EDGE, BOX_GPU_COOKIE_EDGE, (uint32_t)layers },
        .format = BOX_GPU_COOKIE_FORMAT,
        .mipLevelCount = BOX_GPU_COOKIE_MIPS,
        .sampleCount = 1
    });
    s->view = wgpuTextureCreateView(s->texture, &(WGPUTextureViewDescriptor){
        .format = BOX_GPU_COOKIE_FORMAT,
        .dimension = WGPUTextureViewDimension_2DArray,
        .baseMipLevel = 0,
        .mipLevelCount = BOX_GPU_COOKIE_MIPS,
        .baseArrayLayer = 0,
        .arrayLayerCount = (uint32_t)layers,
        .aspect = WGPUTextureAspect_All
    });
    for (i = 0; i < layers; i ++) {
        for (m = 0; m < BOX_GPU_COOKIE_MIPS; m ++) {
            s->levels[i][m] = wgpuTextureCreateView(s->texture, &(WGPUTextureViewDescriptor){
                .format = BOX_GPU_COOKIE_FORMAT,
                .dimension = WGPUTextureViewDimension_2D,
                .baseMipLevel = (uint32_t)m,
                .mipLevelCount = 1,
                .baseArrayLayer = (uint32_t)i,
                .arrayLayerCount = 1,
                .aspect = WGPUTextureAspect_All
            });
        }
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

/** Get whether a view shades with the cookie of clouds whose shape the backend has.
 *
 * @param gpu The backend
 * @param v The view
 * @return Whether it does
 */
static bool box_gpu_cookie_reads(
    box_gpu_t *gpu,
    const box_render_view_t *v)
{
    const box_render_view_cookie_t *k = &v->lights.cookie;
    const box_gpu_texture_t *tex = k->texture ? box_gpu_texture_get(gpu, k->texture) : NULL;

    return v->lights.enabled && v->lights.directional && tex && tex->width &&
        k->projection == BOX_RENDER_COOKIE_CLOUDS && v->lights.sun[1] > 0 &&
        (v->features & BOX_RENDER_FEATURE_COOKIES) && box_gpu_texture_cookie(gpu, k->texture);
}

/** Get the coordinate of the clouds, in repeats of the shape, the light through a world
 * position crosses the layer at.
 *
 * @param v The view
 * @param p The position
 * @param out Receives the coordinate
 */
static void box_gpu_cookie_coord(
    const box_render_view_t *v,
    const double *p,
    double *out)
{
    const box_render_view_cookie_t *k = &v->lights.cookie;
    const float *l = v->lights.sun;
    double up = (double)k->height - p[1];
    int32_t i;
    for (i = 0; i < 2; i ++) {
        double plane = p[i * 2] + (double)l[i * 2] / (double)l[1] * up;
        out[i] = (plane + (double)k->offset[i]) * (double)k->inv_size + (double)k->tile[i];
    }
}

/** Add a world position to what a view sees of the clouds.
 *
 * @param v The view
 * @param p The position
 * @param b The bounds
 */
static void box_gpu_cookie_extend(
    const box_render_view_t *v,
    const double *p,
    box_gpu_cookie_bounds_t *b)
{
    double coord[2];
    int32_t i;
    box_gpu_cookie_coord(v, p, coord);
    for (i = 0; i < 2; i ++) {
        b->lo[i] = b->any ? glm_min(b->lo[i], coord[i]) : coord[i];
        b->hi[i] = b->any ? glm_max(b->hi[i], coord[i]) : coord[i];
    }

    b->any = true;
}

/** Add what a camera sees below the clouds up to a view depth to what a view sees of them: the
 * corners of its frustum below the layer and the points its edges cross the layer at.
 *
 * @param v The view
 * @param proj Projection of the view
 * @param view View matrix of the camera
 * @param eye World position of the camera
 * @param depth The view depth
 * @param b The bounds
 */
static void box_gpu_cookie_frustum(
    const box_render_view_t *v,
    mat4 proj,
    const vec4 *view,
    const float *eye,
    double depth,
    box_gpu_cookie_bounds_t *b)
{
    double corners[8][3], height = (double)v->lights.cookie.height;
    bool ortho = proj[2][3] == 0;
    int32_t i, j, a;
    for (i = 0; i < 8; i ++) {
        double d = i & 4 ? depth : (double)v->camera_data.near_;
        double nx = i & 1 ? 1 : -1, ny = i & 2 ? 1 : -1;
        double x = ortho
            ? (nx - (double)proj[3][0]) / (double)proj[0][0]
            : d * (nx + (double)proj[2][0]) / (double)proj[0][0];
        double y = ortho
            ? (ny - (double)proj[3][1]) / (double)proj[1][1]
            : d * (ny + (double)proj[2][1]) / (double)proj[1][1];
        for (a = 0; a < 3; a ++) {
            corners[i][a] = (double)eye[a] + x * (double)view[a][0] +
                y * (double)view[a][1] - d * (double)view[a][2];
        }

        if (corners[i][1] < height) {
            box_gpu_cookie_extend(v, corners[i], b);
        }
    }

    for (i = 0; i < 8; i ++) {
        for (j = 1; j < 8; j <<= 1) {
            const double *p = corners[i], *q = corners[i | j];
            if ((i & j) || (p[1] < height) == (q[1] < height)) {
                continue;
            }

            double s = (height - p[1]) / (q[1] - p[1]), cross[3];
            for (a = 0; a < 3; a ++) {
                cross[a] = p[a] + (q[a] - p[a]) * s;
            }

            box_gpu_cookie_extend(v, cross, b);
        }
    }
}

/** Get what a view sees of the clouds up to a view depth: what the frustums of its camera and
 * of its planar reflections see below the layer, the point above its camera when none is.
 *
 * @param packet The packet
 * @param v The view
 * @param proj Projection of the view
 * @param depth The view depth
 * @return The bounds
 */
static box_gpu_cookie_bounds_t box_gpu_cookie_sees(
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    mat4 proj,
    double depth)
{
    box_gpu_cookie_bounds_t result = {0};
    const float *eye = v->camera_transform[3];
    int32_t i;
    box_gpu_cookie_frustum(v, proj, v->view_matrix, eye, depth, &result);
    for (i = 0; i < v->planar_count; i ++) {
        const box_render_planar_t *rec = ecs_vec_get_t(&packet->planar_reflections,
            box_render_planar_t, v->planar_first + i);
        box_gpu_cookie_frustum(v, proj, rec->view_matrix, rec->camera, depth, &result);
    }

    if (!result.any) {
        box_gpu_cookie_extend(v, (double[3]){ eye[0], eye[1], eye[2] }, &result);
    }

    return result;
}

/** Get whether bounds fit a share of a window at a rate, with the margins of the window and
 * the snap of its start.
 *
 * @param b The bounds
 * @param rate Texels per repeat of the shape
 * @param share The share
 * @return Whether they fit
 */
static bool box_gpu_cookie_fits(
    const box_gpu_cookie_bounds_t *b,
    int32_t rate,
    double share)
{
    double room = (double)BOX_GPU_COOKIE_EDGE * share -
        (double)(2 * BOX_GPU_COOKIE_MARGIN + BOX_GPU_COOKIE_STEP);

    return (b->hi[0] - b->lo[0]) * rate <= room && (b->hi[1] - b->lo[1]) * rate <= room;
}

/** Add a window to what a view needs.
 *
 * @param n What the view needs
 * @param rate Texels per repeat of the shape
 * @param b What the window must hold, NULL for all of the clouds
 */
static void box_gpu_cookie_add(
    box_gpu_cookie_need_t *n,
    int32_t rate,
    const box_gpu_cookie_bounds_t *b)
{
    int32_t i, at = n->count ++;
    n->rate[at] = rate;
    for (i = 0; i < 2; i ++) {
        n->lo[at][i] = b ? (int64_t)floor(b->lo[i] * rate) - BOX_GPU_COOKIE_MARGIN : 0;
        n->hi[at][i] = b ? (int64_t)ceil(b->hi[i] * rate) + BOX_GPU_COOKIE_MARGIN : 0;
    }
}

/** Get the windows a view needs: one at the texel density of the shape, a power of two at most
 * its width, when it holds what the view sees, by a margin unless the view read one before.
 *
 * Else per density, halved each time, a window that holds what it sees up to the depth that
 * fills BOX_GPU_COOKIE_FILL of it, until one holds all it sees.
 *
 * At the latest that is the one over the 32 repeats that holds all of the clouds, which a view
 * without a far plane always ends with.
 *
 * @param gpu The backend
 * @param t The target
 * @param packet The packet
 * @param v The view
 * @param single The view read one window before
 * @return The windows it needs
 */
static box_gpu_cookie_need_t box_gpu_cookie_need(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    bool single)
{
    const box_render_view_cookie_t *k = &v->lights.cookie;
    const box_gpu_texture_t *tex = box_gpu_texture_get(gpu, k->texture);
    double far = (double)v->camera_data.far_, near = (double)v->camera_data.near_;
    int32_t least = BOX_GPU_COOKIE_EDGE / BOX_RENDER_CLOUD_WEATHER_TILES;
    int32_t rate = least, i;
    box_gpu_cookie_need_t result = {
        .shape = k->texture,
        .serial = box_gpu_texture_serial(gpu, k->texture),
        .threshold = k->threshold,
        .softness = k->softness
    };
    mat4 proj;
    box_camera_projection(&v->camera_data,
        (float)t->desc.point_width, (float)t->desc.point_height, proj);
    while ((uint32_t)rate * 2 <= tex->width) {
        rate *= 2;
    }

    while (rate > least && result.count < BOX_GPU_COOKIE_LEVELS - 1) {
        box_gpu_cookie_bounds_t b = far > 0 ? box_gpu_cookie_sees(packet, v, proj, far)
            : (box_gpu_cookie_bounds_t){0};
        if (far > 0 && box_gpu_cookie_fits(&b, rate, single || result.count ? 1.0 : 0.9)) {
            box_gpu_cookie_add(&result, rate, &b);
            goto done;
        }

        b = box_gpu_cookie_sees(packet, v, proj, near);
        if (box_gpu_cookie_fits(&b, rate, BOX_GPU_COOKIE_FILL)) {
            double lo = near, hi = far > 0 ? far : near * 1e12;
            for (i = 0; i < BOX_GPU_COOKIE_SEARCH; i ++) {
                double mid = sqrt(lo * hi);
                box_gpu_cookie_bounds_t m = box_gpu_cookie_sees(packet, v, proj, mid);
                if (box_gpu_cookie_fits(&m, rate, BOX_GPU_COOKIE_FILL)) {
                    lo = mid;
                    b = m;
                } else {
                    hi = mid;
                }
            }

            box_gpu_cookie_add(&result, rate, &b);
        }

        rate /= 2;
    }

    box_gpu_cookie_add(&result, least, NULL);
done:
    return result;
}

/** Get whether a window holds what a view needs of it.
 *
 * @param w The window
 * @param n What the view needs
 * @param i The window it needs
 * @return Whether it does
 */
static bool box_gpu_cookie_holds(
    const box_gpu_cookie_window_t *w,
    const box_gpu_cookie_need_t *n,
    int32_t i)
{
    int64_t period = (int64_t)n->rate[i] * BOX_RENDER_CLOUD_WEATHER_TILES;
    bool result = w->rate == n->rate[i];
    int32_t a;
    for (a = 0; a < 2 && result && period > BOX_GPU_COOKIE_EDGE; a ++) {
        int64_t d = ((n->lo[i][a] - w->start[a]) % period + period) % period;
        result = d + n->hi[i][a] - n->lo[i][a] < BOX_GPU_COOKIE_EDGE;
    }

    return result;
}

/** Get whether a set was baked from the clouds a view needs.
 *
 * @param s The set
 * @param n What the view needs
 * @return Whether it was
 */
static bool box_gpu_cookie_same(
    const box_gpu_cookie_set_t *s,
    const box_gpu_cookie_need_t *n)
{
    return s->texture && s->shape == n->shape && s->serial == n->serial &&
        s->threshold == n->threshold && s->softness == n->softness;
}

/** Get whether a set holds all a view needs.
 *
 * @param s The set
 * @param n What the view needs
 * @return Whether it does
 */
static bool box_gpu_cookie_covers(
    const box_gpu_cookie_set_t *s,
    const box_gpu_cookie_need_t *n)
{
    bool result = box_gpu_cookie_same(s, n) && s->count == n->count;
    int32_t i;
    for (i = 0; i < n->count && result; i ++) {
        result = box_gpu_cookie_holds(&s->windows[i], n, i);
    }

    return result;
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

/** Record a pass that draws regions of a level of a window.
 *
 * @param gpu The backend
 * @param target View of the level
 * @param encoder The encoder
 * @param m The level
 * @param pipeline The pipeline
 * @param group The group
 * @param regions The regions of the level
 * @param count Regions
 */
static void box_gpu_cookie_pass(
    box_gpu_t *gpu,
    WGPUTextureView target,
    WGPUCommandEncoder encoder,
    int32_t m,
    WGPURenderPipeline pipeline,
    WGPUBindGroup group,
    const box_gpu_cookie_region_t *regions,
    int32_t count)
{
    WGPURenderPassColorAttachment attachment = {
        .view = target,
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

/** Record the bake of regions of the first level of a window of a set and the mips above them.
 *
 * @param gpu The backend
 * @param c The cookie state
 * @param index Index of the set
 * @param layer Layer of the window
 * @param encoder The encoder
 * @param regions The regions of the first level
 * @param count Regions
 */
static void box_gpu_cookie_bake(
    box_gpu_t *gpu,
    box_gpu_cookies_t *c,
    int32_t index,
    int32_t layer,
    WGPUCommandEncoder encoder,
    const box_gpu_cookie_region_t *regions,
    int32_t count)
{
    box_gpu_cookie_set_t *s = &c->sets[index];
    const box_gpu_cookie_window_t *w = &s->windows[layer];
    uint64_t offset = (uint64_t)(index * BOX_GPU_COOKIE_LEVELS + layer) * BOX_GPU_COOKIE_STRIDE;
    box_gpu_cookie_uniforms_t u = {
        .shape = { s->threshold, s->softness, (float)w->rate, 0 },
        .window = { (int32_t)w->start[0], (int32_t)w->start[1], BOX_GPU_COOKIE_EDGE, 0 }
    };
    WGPUBindGroupEntry bake[3] = {
        { .binding = 0, .buffer = c->uniforms, .offset = offset,
            .size = sizeof(box_gpu_cookie_uniforms_t) },
        { .binding = 1, .textureView = box_gpu_texture_cookie(gpu, s->shape) },
        { .binding = 2, .sampler = box_gpu_texture_sampler(gpu, WrapRepeat, 1) }
    };
    box_gpu_cookie_region_t levels[2];
    int32_t i, m;
    box_gpu_queue_write_buffer(gpu->queue, c->uniforms, offset, &u, sizeof(u));
    box_gpu_cookie_pass(gpu, s->levels[layer][0], encoder, 0,
        box_gpu_pipeline_render(c->bake_stage.current),
        box_gpu_group_get(gpu, &s->bake_groups[layer], c->bake_layout, bake, 3),
        regions, count);
    for (m = 1; m < BOX_GPU_COOKIE_MIPS; m ++) {
        int32_t edge = BOX_GPU_COOKIE_EDGE >> m;
        int32_t round = (1 << m) - 1;
        WGPUBindGroupEntry mip[1] = {
            { .binding = 3, .textureView = s->levels[layer][m - 1] }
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

        box_gpu_cookie_pass(gpu, s->levels[layer][m], encoder, m,
            box_gpu_pipeline_render(c->mip_stage.current),
            box_gpu_group_get(gpu, &s->mip_groups[layer][m], c->mip_layout, mip, 1),
            levels, count);
    }
}

/** Get the regions of the first level a move of a window enters: a strip of columns across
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

/** Make a window of a set hold what a view needs of it: moved over the texels it needs, around
 * their middle, baking the strips it enters, or baked anew at another rate.
 *
 * @param gpu The backend
 * @param c The cookie state
 * @param index Index of the set
 * @param i The window
 * @param encoder The encoder
 * @param n What the view needs
 */
static void box_gpu_cookie_move(
    box_gpu_t *gpu,
    box_gpu_cookies_t *c,
    int32_t index,
    int32_t i,
    WGPUCommandEncoder encoder,
    const box_gpu_cookie_need_t *n)
{
    box_gpu_cookie_window_t *w = &c->sets[index].windows[i];
    int64_t period = (int64_t)n->rate[i] * BOX_RENDER_CLOUD_WEATHER_TILES, start[2];
    box_gpu_cookie_region_t regions[2];
    int32_t a, count;
    if (box_gpu_cookie_holds(w, n, i)) {
        goto done;
    }

    for (a = 0; a < 2; a ++) {
        int64_t mid = (n->lo[i][a] + n->hi[i][a]) / 2 - BOX_GPU_COOKIE_EDGE / 2;
        int64_t snapped = (int64_t)floor((double)mid / BOX_GPU_COOKIE_STEP) * BOX_GPU_COOKIE_STEP;
        start[a] = ((snapped % period) + period) % period;
    }

    if (w->rate == n->rate[i]) {
        count = box_gpu_cookie_moved(w->start, start, period, regions);
    } else {
        regions[0] = (box_gpu_cookie_region_t){ 0, 0, BOX_GPU_COOKIE_EDGE, BOX_GPU_COOKIE_EDGE };
        count = 1;
    }

    w->rate = n->rate[i];
    w->start[0] = start[0];
    w->start[1] = start[1];
    box_gpu_cookie_bake(gpu, c, index, i, encoder, regions, count);
done:
    return;
}

/** Get the set a view reads: one that holds all it needs, else the one it read before when no
 * other view read it in the packet, else a free one or the one no view read for the longest,
 * whose windows are moved or baked to hold what it needs.
 *
 * @param gpu The backend
 * @param c The cookie state
 * @param encoder The encoder
 * @param view The view
 * @param n What the view needs
 * @return Index of the set, -1 when the views of the packet read every set
 */
static int32_t box_gpu_cookie_place(
    box_gpu_t *gpu,
    box_gpu_cookies_t *c,
    WGPUCommandEncoder encoder,
    uint64_t view,
    const box_gpu_cookie_need_t *n)
{
    int32_t i, result = -1;
    for (i = 0; i < BOX_GPU_COOKIE_SETS && result < 0; i ++) {
        if (box_gpu_cookie_covers(&c->sets[i], n)) {
            result = i;
        }
    }

    for (i = 0; i < BOX_GPU_COOKIE_SETS && result < 0; i ++) {
        const box_gpu_cookie_set_t *s = &c->sets[i];
        if (s->texture && s->owner == view && s->used != c->packet) {
            result = i;
        }
    }

    for (i = 0; i < BOX_GPU_COOKIE_SETS && result < 0; i ++) {
        if (!c->sets[i].texture) {
            result = i;
        }
    }

    if (result < 0) {
        for (i = 0; i < BOX_GPU_COOKIE_SETS; i ++) {
            const box_gpu_cookie_set_t *s = &c->sets[i];
            if (s->used != c->packet && (result < 0 || s->used < c->sets[result].used)) {
                result = i;
            }
        }
    }

    if (result < 0) {
        goto done;
    }

    box_gpu_cookie_set_t *s = &c->sets[result];
    if (!box_gpu_cookie_covers(s, n)) {
        if (!box_gpu_cookie_same(s, n)) {
            box_gpu_cookie_release(s);
        }

        box_gpu_cookie_create(gpu, s, n->count);
        s->shape = n->shape;
        s->serial = n->serial;
        s->threshold = n->threshold;
        s->softness = n->softness;
        s->count = n->count;
        s->owner = view;
        for (i = 0; i < n->count; i ++) {
            box_gpu_cookie_move(gpu, c, result, i, encoder, n);
        }
    }

    s->used = c->packet;
done:
    return result;
}

/** Get the reader of a view, a free one for a view without one.
 *
 * @param c The cookie state
 * @param view The view
 * @return The reader, NULL when every reader is taken
 */
static box_gpu_cookie_reader_t* box_gpu_cookie_reader(
    box_gpu_cookies_t *c,
    uint64_t view)
{
    box_gpu_cookie_reader_t *result = NULL;
    int32_t i;
    for (i = 0; i < BOX_GPU_COOKIE_READERS && !result; i ++) {
        if (c->readers[i].view == view) {
            result = &c->readers[i];
        }
    }

    for (i = 0; i < BOX_GPU_COOKIE_READERS && !result; i ++) {
        if (!c->readers[i].view) {
            result = &c->readers[i];
            *result = (box_gpu_cookie_reader_t){ .view = view, .set = -1 };
        }
    }

    return result;
}

/** Free the sets and readers no view read for BOX_GPU_COOKIE_KEEP packets.
 *
 * @param c The cookie state
 */
static void box_gpu_cookie_sweep(
    box_gpu_cookies_t *c)
{
    int32_t i;
    for (i = 0; i < BOX_GPU_COOKIE_SETS; i ++) {
        if (c->sets[i].texture && c->sets[i].used < c->packet - BOX_GPU_COOKIE_KEEP) {
            box_gpu_cookie_release(&c->sets[i]);
        }
    }

    for (i = 0; i < BOX_GPU_COOKIE_READERS; i ++) {
        if (c->readers[i].view && c->readers[i].seen < c->packet - BOX_GPU_COOKIE_KEEP) {
            c->readers[i].view = 0;
        }
    }
}

void box_gpu_cookie_update(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    const box_render_packet_t *packet,
    const box_render_target_t *frame,
    WGPUCommandEncoder encoder)
{
    box_gpu_cookies_t *c = gpu->cookies;
    int32_t i, count = ecs_vec_count(&packet->views);
    if (c->packet != packet->frame) {
        c->packet = packet->frame;
        box_gpu_cookie_sweep(c);
    }

    if (!box_gpu_cookie_pipelines(gpu, c)) {
        goto done;
    }

    if (!c->uniforms) {
        c->uniforms = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
            .size = BOX_GPU_COOKIE_STRIDE * BOX_GPU_COOKIE_SETS * BOX_GPU_COOKIE_LEVELS
        });
    }

    for (i = 0; i < count; i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&packet->views, box_render_view_t, i);
        box_gpu_cookie_reader_t *r = NULL;
        if (box_render_target_has_view(frame, v) && box_gpu_cookie_reads(gpu, v)) {
            r = box_gpu_cookie_reader(c, v->view);
        }

        if (!r || r->seen == c->packet) {
            continue;
        }

        bool single = r->set >= 0 && c->sets[r->set].count == 1;
        box_gpu_cookie_need_t n = box_gpu_cookie_need(gpu, t, packet, v, single);
        r->set = box_gpu_cookie_place(gpu, c, encoder, v->view, &n);
        r->seen = c->packet;
    }

done:
    return;
}

const box_gpu_cookie_set_t* box_gpu_cookie_set(
    const box_gpu_t *gpu,
    const box_render_view_t *v)
{
    const box_gpu_cookies_t *c = gpu->cookies;
    const box_gpu_cookie_set_t *result = NULL;
    int32_t i;
    for (i = 0; i < BOX_GPU_COOKIE_READERS && !result; i ++) {
        const box_gpu_cookie_reader_t *r = &c->readers[i];
        if (r->view == v->view && r->seen == c->packet && r->set >= 0) {
            result = &c->sets[r->set];
        }
    }

    return result;
}

void box_gpu_cookie_levels(
    const box_gpu_cookie_set_t *s,
    const box_render_view_t *v,
    box_gpu_view_uniforms_t *u)
{
    const float *eye = v->camera_transform[3];
    const float *l = v->lights.sun;
    double up = (double)v->lights.cookie.height - (double)eye[1], coord[2], plane[2];
    int32_t i, a;
    box_gpu_cookie_coord(v, (double[3]){ eye[0], eye[1], eye[2] }, coord);
    for (a = 0; a < 2; a ++) {
        plane[a] = (double)eye[a * 2] + (double)l[a * 2] / (double)l[1] * up;
    }

    u->cookie_config[2] = 0;
    u->cookie_config[3] = (uint32_t)s->count;
    for (i = 0; i < s->count; i ++) {
        const box_gpu_cookie_window_t *w = &s->windows[i];
        int32_t halvings = 0;
        while ((s->windows[0].rate >> halvings) > w->rate) {
            halvings ++;
        }

        double scale = 1.0 / (double)(1 << halvings);
        int64_t period = (int64_t)w->rate * BOX_RENDER_CLOUD_WEATHER_TILES;
        u->cookie_config[2] |= ((uint32_t)i | ((uint32_t)halvings << 4)) << (8 * i);
        for (a = 0; a < 2; a ++) {
            double uv = (plane[a] + (double)u->cookie_offset[a]) * (double)u->cookie[0] * scale;
            double texel = coord[a] * w->rate;
            double from = texel - (double)w->start[a] - BOX_GPU_COOKIE_EDGE / 2;
            double place = from - floor(from / (double)period + 0.5) * (double)period +
                BOX_GPU_COOKIE_EDGE / 2;
            double at = texel / BOX_GPU_COOKIE_EDGE;
            u->cookie_levels[i][a] = (float)(at - floor(at) - uv);
            u->cookie_levels[i][a + 2] = (float)(place / BOX_GPU_COOKIE_EDGE - uv);
        }
    }
}

#endif
