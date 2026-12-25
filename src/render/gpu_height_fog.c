/**
 * @file render/gpu_height_fog.c
 * @brief The height fog of the views of the webgpu backend, which their forward passes apply: in
 * the view uniforms, which every fragment that fogs itself reads, and the draws that fog the
 * background, with it and with the fog of the sectors.
 */

#include "gpu.h"
#include "gpu_atmosphere.h"
#include "gpu_fog_volume.h"
#include "gpu_layout.h"
#include "gpu_portal_stencil.h"
#include <stddef.h>

#ifdef BOX_RENDER_WGPU

/** Highest phase asymmetry of the glow of a fog colored by the atmosphere */
#define BOX_GPU_FOG_ANISOTROPY_MAX (0.92f)

/** Texels of the fog in scatter color of the atmosphere: the ambient and the glow */
#define BOX_GPU_FOG_SKY_TEXELS (2u)

struct box_gpu_height_fogs_t {
    const box_gpu_layout_t *layout; /**< The view group alone */
    box_gpu_pipeline_set_t pipelines; /**< Background pipeline per color format */
    box_gpu_pipeline_set_t sectors; /**< Background pipeline of the sectors per color format */
};

void box_gpu_height_fog_init(
    box_gpu_t *gpu)
{
    box_gpu_height_fogs_t *h = ecs_os_calloc_t(box_gpu_height_fogs_t);
    h->layout = box_gpu_layout_get(gpu, &gpu->view_layout, 1);
    gpu->height_fog = h;
}

void box_gpu_height_fog_fini(
    box_gpu_t *gpu)
{
    box_gpu_height_fogs_t *h = gpu->height_fog;
    if (h) {
        box_gpu_pipeline_set_fini(&h->pipelines);
        box_gpu_pipeline_set_fini(&h->sectors);
        ecs_os_free(h);
        gpu->height_fog = NULL;
    }
}

/** Get the index of the sector the Water whose body is the fog of a view is in.
 *
 * @param v The view
 * @return The sector, 0 for the outdoors
 */
static int32_t box_gpu_height_fog_sector(
    const box_render_view_t *v)
{
    return glm_max(0, (int32_t)(v->height_fog.owner % BOX_SECTOR_OWNER_SECOND) - 1);
}

void box_gpu_height_fog_uniforms(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    box_gpu_view_uniforms_t *view)
{
    const box_render_view_lights_t *l = &v->lights;
    const HeightFog *f = &v->height_fog.settings;
    box_gpu_height_fog_t *u = &view->height_fog;
    int32_t c;
    ecs_os_memset_t(u, 0, box_gpu_height_fog_t);
    if (!v->height_fog.enabled) {
        goto done;
    }

    u->mode[0] = view->fog_grid[3] > 0.0f
        ? BOX_GPU_HEIGHT_FOG_BLENDED
        : BOX_GPU_HEIGHT_FOG_ALL;
    u->mode[1] = v->height_fog.water;
    u->mode[2] = v->height_fog.water && v->height_fog.window;
    u->mode[3] = v->height_fog.water && v->height_fog.lit;
    u->color[0] = box_srgb8_to_linear(f->color.r);
    u->color[1] = box_srgb8_to_linear(f->color.g);
    u->color[2] = box_srgb8_to_linear(f->color.b);
    u->color[3] = f->density;
    u->params[0] = v->height_fog.water ? v->height_fog.time : f->falloff;
    u->params[1] = f->base_height;
    u->params[2] = f->max_opacity;
    u->params[3] = l->enabled ? 1.0f : 0.0f;
    if (l->directional && glm_vec3_norm(ECS_CONST_CAST(float*, l->sun)) > 1e-6f) {
        glm_vec3_normalize_to(ECS_CONST_CAST(float*, l->sun), u->sun);
        u->sun[3] = 1.0f;
    }

    for (c = 0; c < 3; c ++) {
        u->sun_color[c] = l->sun_color[c] / GLM_PIf * f->sun_inscatter;
        u->ambient[c] = (l->ambient_sky[c] + l->ambient_ground[c]) * 0.5f *
            f->ambient_inscatter;
    }

    if (u->mode[3]) {
        glm_vec3_copy(ECS_CONST_CAST(float*, v->height_fog.light), u->ambient);
    }

    if (v->height_fog.water) {
        ecs_os_memcpy_n(u->caustics, v->height_fog.caustics, float, 4);
        u->caustics_reach[0] = v->height_fog.caustics[4];
        u->caustics_reach[1] = v->height_fog.caustics[5];
        u->caustics_reach[2] = (float)box_gpu_height_fog_sector(v);
    }

    if (box_gpu_atmosphere_fogs(gpu, v)) {
        const box_render_view_atmos_t *a = &v->atmos;
        glm_vec4_zero(u->sun);
        if (glm_vec3_norm(ECS_CONST_CAST(float*, a->fog_light)) > 1e-6f) {
            glm_vec3_normalize_to(ECS_CONST_CAST(float*, a->fog_light), u->sun);
            u->sun[3] = 1.0f;
        }

        u->atmos[0] = 1.0f;
        u->atmos[1] = glm_clamp(a->mie_anisotropy, 0.0f, BOX_GPU_FOG_ANISOTROPY_MAX);
        u->atmos[2] = f->sun_inscatter;
        u->atmos[3] = f->ambient_inscatter;
    }

done:
    return;
}

/** Record the copy of the fog in scatter color of the atmosphere into the uniforms of a view at
 * an offset of the view buffer.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param texture The fog in scatter color (box_gpu_atmosphere_fog)
 * @param offset Offset of the uniforms of the view
 */
static void box_gpu_height_fog_copy(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    WGPUTexture texture,
    uint64_t offset)
{
    WGPUTexelCopyTextureInfo src = { .texture = texture, .aspect = WGPUTextureAspect_All };
    WGPUTexelCopyBufferInfo dst = {
        .layout = {
            .offset = offset + offsetof(box_gpu_view_uniforms_t, height_fog) +
                offsetof(box_gpu_height_fog_t, sky),
            .bytesPerRow = BOX_GPU_ROW_ALIGN,
            .rowsPerImage = 1
        },
        .buffer = gpu->view_buffer
    };
    WGPUExtent3D extent = { BOX_GPU_FOG_SKY_TEXELS, 1, 1 };
    box_gpu_encoder_copy_texture_to_buffer(encoder, &src, &dst, &extent);
}

void box_gpu_height_fog_record(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    int32_t slot)
{
    WGPUTexture texture = v->height_fog.enabled && box_gpu_atmosphere_fogs(gpu, v)
        ? box_gpu_atmosphere_fog(gpu, t, packet, v)
        : NULL;
    uint64_t offset = (uint64_t)slot * BOX_GPU_VIEW_STRIDE;
    uint64_t unfogged = box_gpu_fog_volumes_unfogged(gpu, slot);
    if (!texture) {
        goto done;
    }

    box_gpu_height_fog_copy(gpu, encoder, texture, offset);
    if (unfogged != offset) {
        box_gpu_height_fog_copy(gpu, encoder, texture, unfogged);
    }

done:
    return;
}

/** Get the pipeline of the background draw into a color format, created on first use and
 * again when the shader was recompiled.
 *
 * A fragment passes where its depth, the clear value 0 of reverse Z, is greater or equal to the
 * depth of the pass, only where no geometry was drawn; there is no depth write. It covers the
 * target with the share of the fog, as the fog covers the sky.
 *
 * @param gpu The backend
 * @param format The format of the color target
 * @param portal Whether it draws only in the region of the stencil reference
 * @return The pipeline, NULL until the shader exists
 */
static WGPURenderPipeline box_gpu_height_fog_pipeline(
    box_gpu_t *gpu,
    WGPUTextureFormat format,
    bool portal)
{
    box_gpu_height_fogs_t *h = gpu->height_fog;

    return box_gpu_pipeline_set_get(gpu, &h->pipelines, portal, &(box_gpu_pass_desc_t){
        .shader = BOX_RENDER_SHADER_HEIGHT_FOG,
        .groups = h->layout,
        .format = format,
        .blend = &box_gpu_blend_over,
        .depth = WGPUCompareFunction_GreaterEqual,
        .portal = portal
    });
}

bool box_gpu_height_fog_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    WGPUTextureFormat format,
    const box_render_view_t *v,
    int32_t slot)
{
    const box_gpu_view_uniforms_t *u = (const box_gpu_view_uniforms_t*)ecs_vec_get_t(
        &gpu->view_data, uint8_t, slot * BOX_GPU_VIEW_STRIDE);
    WGPURenderPipeline pipeline = gpu->height_fog &&
        u->height_fog.mode[0] == BOX_GPU_HEIGHT_FOG_ALL
        ? box_gpu_height_fog_pipeline(gpu, format, v->outer != 0)
        : NULL;
    bool result = pipeline != NULL;
    if (result) {
        box_gpu_pass_bind_pipeline(pass, pipeline);
        box_gpu_pass_draw(pass, 3, 1, 0, 0);
    }

    return result;
}

/** Find the sector whose sky the pixels of a region of a view show.
 *
 * @param packet The packet
 * @param v The view
 * @param region The region
 * @return Index of the sector, 0 for the outdoors
 */
static int32_t box_gpu_sector_fog_sky(
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    int32_t region)
{
    int32_t i, result = 0;
    for (i = 0; i < v->region_count; i ++) {
        const box_render_portal_region_t *r = ecs_vec_get_t(
            &packet->portal_regions, box_render_portal_region_t, v->region_first + i);
        if (r->sky & (1ull << region)) {
            result = i;
            break;
        }
    }

    return result;
}

bool box_gpu_sector_fog_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    WGPUTextureFormat format,
    const box_render_packet_t *packet,
    const box_render_view_t *v)
{
    box_gpu_height_fogs_t *h = gpu->height_fog;
    WGPURenderPipeline pipeline = h && v->sector_fog
        ? box_gpu_pipeline_set_get(gpu, &h->sectors, 0, &(box_gpu_pass_desc_t){
            .shader = BOX_RENDER_SHADER_HEIGHT_FOG,
            .groups = h->layout,
            .vertex = "sector_vs",
            .fragment = "sector_fs",
            .format = format,
            .blend = &box_gpu_blend_over,
            .depth = WGPUCompareFunction_GreaterEqual,
            .portal = true
        })
        : NULL;
    bool result = false;
    int32_t region = -1;

    while (pipeline && box_gpu_portal_stencil_next(pass, v, &region)) {
        box_gpu_pass_bind_pipeline(pass, pipeline);
        box_gpu_pass_draw(pass, 3, 1, 0,
            (uint32_t)box_gpu_sector_fog_sky(packet, v, region));
        result = true;
    }

    return result;
}

#endif
