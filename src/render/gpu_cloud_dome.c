/**
 * @file render/gpu_cloud_dome.c
 * @brief Cloud domes of the webgpu backend.
 *
 * A dome holds each cloud layer of a view seen from a camera along the directions of a
 * hemisphere, folded octahedrally. A sky draw reads it where the camera of the dome saw the point
 * its ray meets a layer, which follows any camera and the wind without making the dome again.
 *
 * A dome is made again over BOX_GPU_CLOUD_DOME_FRAMES frames while the other one is read, once
 * the light, the sky or the distance a layer moved drifts too far from what it holds.
 */

#include "gpu_cloud_dome.h"
#include <math.h>

#ifdef BOX_RENDER_WGPU

/** Most texels along an edge of a cloud dome */
#define BOX_GPU_CLOUD_DOME_MAX (1024u)

/** Fewest texels along an edge of a cloud dome */
#define BOX_GPU_CLOUD_DOME_MIN (256u)

/** Frames a cloud dome is made again over when what it holds drifted from what a view sees */
#define BOX_GPU_CLOUD_DOME_FRAMES (16u)

/** Fraction of the height of a cloud layer above or below the camera that the wind moves the
 * layer by, relative to what the dome holds, before the dome is made again */
#define BOX_GPU_CLOUD_DOME_DRIFT (0.02f)

/** Cosine of the angle the sun or the moon turns by before a cloud dome is made again */
#define BOX_GPU_CLOUD_DOME_TURN (0.99999f)

/** Change of a color of the light or the sky, relative to its largest channel, before a cloud
 * dome is made again */
#define BOX_GPU_CLOUD_DOME_COLOR (0.01f)

uint32_t box_gpu_cloud_dome_size(
    float height,
    mat4 proj)
{
    float angle = 2.0f * atanf(1.0f / glm_max(fabsf(proj[1][1]), 1e-6f)) /
        glm_max(0.5f * height, 1.0f);
    float edge = sqrtf(2.0f * GLM_PIf) / glm_max(angle, 1e-6f);
    uint32_t result = BOX_GPU_CLOUD_DOME_MIN;
    while (result < BOX_GPU_CLOUD_DOME_MAX && (float)result * 1.41421356f < edge) {
        result *= 2;
    }

    return result;
}

/** Make the textures of the domes the size and with the slices they need, none without layers.
 *
 * @param gpu The backend
 * @param d The domes
 * @param size Texels along an edge
 * @param layers Cloud layers of the view
 * @return Whether they were made again, which leaves both empty
 */
static bool box_gpu_cloud_dome_textures(
    box_gpu_t *gpu,
    box_gpu_cloud_dome_t *d,
    uint32_t size,
    int32_t layers)
{
    bool result = !(d->size == size && d->layers == layers && (d->textures[0] || !layers));
    int32_t i;
    if (!result) {
        goto done;
    }

    box_gpu_cloud_dome_fini(d);
    d->size = size;
    d->layers = layers;
    for (i = 0; i < 2 && layers > 0; i ++) {
        d->textures[i] = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
            .usage = WGPUTextureUsage_StorageBinding | WGPUTextureUsage_TextureBinding,
            .dimension = WGPUTextureDimension_2D,
            .size = { size, size, (uint32_t)layers },
            .format = WGPUTextureFormat_RGBA16Float,
            .mipLevelCount = 1,
            .sampleCount = 1
        });
        d->views[i] = wgpuTextureCreateView(d->textures[i], &(WGPUTextureViewDescriptor){
            .format = WGPUTextureFormat_RGBA16Float,
            .dimension = WGPUTextureViewDimension_2DArray,
            .mipLevelCount = 1,
            .arrayLayerCount = (uint32_t)layers,
            .aspect = WGPUTextureAspect_All
        });
    }

done:
    return result;
}

/** Check whether uniforms give the cloud layers a dome holds: the same layers with the same
 * textures, shapes and tints, on the same side of the camera, in the same medium.
 *
 * @param now Texture handles of the layers of the uniforms
 * @param u The uniforms
 * @param ref The uniforms the dome was made from
 * @param clouds Texture handles of the layers then
 * @return Whether the dome holds the layers of the uniforms
 */
static bool box_gpu_cloud_dome_same(
    const uint32_t *now,
    const box_gpu_atmos_uniforms_t *u,
    const box_gpu_atmos_uniforms_t *ref,
    const uint32_t *clouds)
{
    bool result = u->clouds[0] == ref->clouds[0] && u->clouds[1] == ref->clouds[1] &&
        !ecs_os_memcmp(&u->medium, &ref->medium, ECS_SIZEOF(u->medium));
    int32_t i;
    for (i = 0; result && i < (int32_t)u->clouds[0]; i ++) {
        const box_gpu_atmos_cloud_t *a = &u->cloud_layers[i], *b = &ref->cloud_layers[i];
        result = now[i] == clouds[i] && a->plane[1] == b->plane[1] &&
            (a->plane[0] > 0.0f) == (b->plane[0] > 0.0f) &&
            !ecs_os_memcmp(a->shape, b->shape, ECS_SIZEOF(a->shape)) &&
            !ecs_os_memcmp(a->tint, b->tint, ECS_SIZEOF(a->tint));
    }

    return result;
}

/** Check whether a color changed by more than BOX_GPU_CLOUD_DOME_COLOR of its largest channel.
 *
 * @param a The color
 * @param b The color it is compared to
 * @return Whether it changed by more
 */
static bool box_gpu_cloud_dome_tinted(
    const float *a,
    const float *b)
{
    float scale = glm_max(glm_max(glm_max(fabsf(b[0]), fabsf(b[1])), fabsf(b[2])), 1e-6f);
    float change = glm_max(glm_max(glm_max(fabsf(a[0] - b[0]), fabsf(a[1] - b[1])),
        fabsf(a[2] - b[2])), fabsf(a[3] - b[3]));

    return change > BOX_GPU_CLOUD_DOME_COLOR * scale;
}

/** Check whether what a view sees of its cloud layers drifted from what its dome holds: the sun
 * or the moon turned, a light or the sky changed color, the aerial perspective changed, or the
 * wind moved a layer by a fraction of its height. The sky draws follow a moving camera.
 *
 * @param u The uniforms of the view
 * @param ref The uniforms the dome was made from
 * @return Whether the dome is to be made again
 */
static bool box_gpu_cloud_dome_drifted(
    const box_gpu_atmos_uniforms_t *u,
    const box_gpu_atmos_uniforms_t *ref)
{
    float km = u->clouds[1];
    bool result = glm_vec3_dot(ECS_CONST_CAST(float*, u->sun), ECS_CONST_CAST(float*, ref->sun))
            < BOX_GPU_CLOUD_DOME_TURN ||
        glm_vec3_dot(ECS_CONST_CAST(float*, u->moon), ECS_CONST_CAST(float*, ref->moon)) <
            BOX_GPU_CLOUD_DOME_TURN ||
        u->moon[3] != ref->moon[3] ||
        box_gpu_cloud_dome_tinted(u->sun_color, ref->sun_color) ||
        box_gpu_cloud_dome_tinted(u->moon_color, ref->moon_color) ||
        box_gpu_cloud_dome_tinted(u->night, ref->night) ||
        u->view[1] != ref->view[1] || u->view[2] != ref->view[2] || u->view[3] != ref->view[3];
    int32_t i, j;
    for (i = 0; !result && i < (int32_t)u->clouds[0]; i ++) {
        const box_gpu_atmos_cloud_t *a = &u->cloud_layers[i], *b = &ref->cloud_layers[i];
        float reach = BOX_GPU_CLOUD_DOME_DRIFT * fabsf(a->plane[0]) * km;
        float shift = 0.0f;
        for (j = 0; j < 2; j ++) {
            float d = a->tile[2 + j] - b->tile[2 + j];
            d -= roundf(d);
            shift += d * d;
        }

        result = sqrtf(shift) * km / glm_max(a->plane[1], 1e-12f) > reach;
    }

    return result;
}

box_gpu_cloud_dome_plan_t box_gpu_cloud_dome_plan(
    box_gpu_t *gpu,
    box_gpu_cloud_dome_t *d,
    box_gpu_atmos_uniforms_t *u,
    const uint32_t *clouds,
    uint32_t size,
    bool same)
{
    box_gpu_cloud_dome_plan_t result = { .dome = -1 };
    int32_t layers = (int32_t)u->clouds[0];
    if (box_gpu_cloud_dome_textures(gpu, d, size, layers > 0 ? layers : 0)) {
        d->front = -1;
        d->back_row = -1;
    }

    if (layers <= 0) {
        goto done;
    }

    if (d->front < 0 || !same ||
        !box_gpu_cloud_dome_same(clouds, u, &d->front_ref, d->front_clouds))
    {
        d->front = d->front < 0 ? 0 : d->front;
        d->front_ref = *u;
        ecs_os_memcpy_n(d->front_clouds, clouds, uint32_t, BOX_CLOUD_LAYER_MAX);
        d->back_row = -1;
        result = (box_gpu_cloud_dome_plan_t){ .dome = d->front, .first = 0, .rows = size };
    } else {
        if (d->back_row < 0 && box_gpu_cloud_dome_drifted(u, &d->front_ref)) {
            d->back_ref = *u;
            d->back_row = 0;
        }

        if (d->back_row >= 0) {
            uint32_t rows = size / BOX_GPU_CLOUD_DOME_FRAMES;
            uint32_t left = size - (uint32_t)d->back_row;
            result = (box_gpu_cloud_dome_plan_t){ .dome = 1 - d->front,
                .first = (uint32_t)d->back_row, .rows = rows < left ? rows : left };
            d->back_row += (int32_t)result.rows;
        }
    }

    u->dome[0] = (float)size;
done:
    return result;
}

void box_gpu_cloud_dome_pass(
    const box_gpu_cloud_dome_t *d,
    const box_gpu_cloud_dome_plan_t *plan,
    box_gpu_atmos_uniforms_t *out)
{
    *out = plan->dome == d->front ? d->front_ref : d->back_ref;
    out->dome[0] = (float)d->size;
    out->dome[1] = out->view[0];
    out->dome[2] = (float)plan->first;
    out->dome[3] = (float)plan->rows;
}

void box_gpu_cloud_dome_made(
    box_gpu_cloud_dome_t *d,
    const box_gpu_cloud_dome_plan_t *plan,
    const uint32_t *clouds)
{
    if (plan->dome >= 0 && plan->dome != d->front && d->back_row >= (int32_t)d->size) {
        d->front = plan->dome;
        d->front_ref = d->back_ref;
        ecs_os_memcpy_n(d->front_clouds, clouds, uint32_t, BOX_CLOUD_LAYER_MAX);
        d->back_row = -1;
    }
}

void box_gpu_cloud_dome_uniforms(
    const box_gpu_cloud_dome_t *d,
    box_gpu_atmos_uniforms_t *u)
{
    int32_t i;
    if (d->front < 0 || u->dome[0] <= 0.0f) {
        ecs_os_memset_n(u->dome, 0, float, 4);
        goto done;
    }

    u->dome[1] = d->front_ref.view[0];
    for (i = 0; i < BOX_CLOUD_LAYER_MAX; i ++) {
        u->dome_uv[i][0] = d->front_ref.cloud_layers[i].plane[2] +
            d->front_ref.cloud_layers[i].tile[0];
        u->dome_uv[i][1] = d->front_ref.cloud_layers[i].plane[3] +
            d->front_ref.cloud_layers[i].tile[1];
    }

done:
    return;
}

void box_gpu_cloud_dome_fini(
    box_gpu_cloud_dome_t *d)
{
    int32_t i;
    for (i = 0; i < 2; i ++) {
        BOX_GPU_RELEASE(d->views[i], wgpuTextureViewRelease);
        BOX_GPU_RELEASE(d->textures[i], wgpuTextureRelease);
    }
}

#endif
