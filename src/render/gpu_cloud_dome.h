/**
 * @file render/gpu_cloud_dome.h
 * @brief Cloud domes of the webgpu backend: the cloud layers of a view seen along the directions
 * of a hemisphere, which its sky draws read for any camera and wind (gpu_cloud_dome.c).
 */

#ifndef BOX_RENDER_GPU_CLOUD_DOME_H
#define BOX_RENDER_GPU_CLOUD_DOME_H

#include "gpu.h"
#include "packet_atmosphere.h"

#ifdef BOX_RENDER_WGPU

/** A cloud layer of the sky draw, as CloudLayer in etc/shaders/atmosphere.wgsl */
typedef struct box_gpu_atmos_cloud_t {
    float plane[4];                 /**< Height above the camera, one over the size, texture
                                     *   coordinate of the camera */
    float shape[4];                 /**< Threshold, softness, density, w unused */
    float tint[4];                  /**< Linear tint, w unused */
    float tile[4];                  /**< Weather tile of the camera along X and Z, offset of the
                                     *   wind over the size along X and Z */
} box_gpu_atmos_cloud_t;

/** Uniforms of an atmosphere pass, as Atmosphere in etc/shaders/atmosphere.wgsl */
typedef struct box_gpu_atmos_uniforms_t {
    box_render_atmosphere_desc_t medium; /**< The medium, the uniforms of the scene LUTs */
    float sun[4];                   /**< Direction toward the sun */
    float sun_color[4];             /**< Top of atmosphere irradiance of the sun */
    float night[4];                 /**< Night floor of the sky view */
    float view[4];                  /**< Altitude, Mie anisotropy, aerial distance and intensity */
    float sun_disk[4];              /**< Cosine and sine of the sun radius, disk intensity */
    float moon[4];                  /**< Direction toward the moon, its illumination */
    float moon_color[4];            /**< Top of atmosphere irradiance of the moon */
    float moon_disk[4];             /**< Cosine and sine of the moon radius, disk intensity
                                     *   times albedo, earthshine */
    mat4 inv_view_proj;             /**< Clip to world space of the view */
    float fog_light[4];             /**< Direction toward the main light, its horizon fade */
    float fog_moon[4];              /**< Radiance toward the moon as the main light, 1 if it is */
    float clouds[4];                /**< Cloud layers of the sky draw, km per world unit */
    box_gpu_atmos_cloud_t cloud_layers[BOX_CLOUD_LAYER_MAX]; /**< By ascending altitude */
    float dome[4];                  /**< Edge of the cloud dome, 0 for none, altitude of the
                                     *   camera it holds the layers from, first row and rows a
                                     *   pass writes */
    float dome_uv[BOX_CLOUD_LAYER_MAX][4]; /**< Texture coordinate of the camera in each layer
                                     *   the dome holds it from, plus its weather tile */
} box_gpu_atmos_uniforms_t;


/** The two cloud domes of a view: the front one its sky draws read and the other one, made over
 * frames when what the view sees drifted from the front one */
typedef struct box_gpu_cloud_dome_t {
    WGPUTexture textures[2];        /**< A cloud layer per slice, seen along the directions of a
                                     *   hemisphere, created on use */
    WGPUTextureView views[2];       /**< Views sampled and written */
    uint32_t size;                  /**< Texels along an edge */
    int32_t layers;                 /**< Slices */
    int32_t front;                  /**< Dome the sky draws read, -1 for none */
    int32_t back_row;               /**< Next row of the other dome to make, -1 while it is not
                                     *   being made */
    box_gpu_atmos_uniforms_t front_ref; /**< Uniforms the front dome was made from */
    uint32_t front_clouds[BOX_CLOUD_LAYER_MAX]; /**< Texture handles of the layers then */
    box_gpu_atmos_uniforms_t back_ref; /**< Uniforms the other dome is being made from */
} box_gpu_cloud_dome_t;

/** The rows of a cloud dome to make in a frame */
typedef struct box_gpu_cloud_dome_plan_t {
    int32_t dome;                   /**< The dome, -1 for none */
    uint32_t first;                 /**< First row */
    uint32_t rows;                  /**< Rows */
} box_gpu_cloud_dome_plan_t;

/** Get the texels along an edge of the cloud dome of a view: a power of two near a texel per two
 * pixels of the view along the directions of a hemisphere.
 *
 * @param height Pixels of the view along y
 * @param proj Projection of the view
 * @return The texels
 */
uint32_t box_gpu_cloud_dome_size(
    float height,
    mat4 proj);

/** Decide which rows of which cloud dome of a view to make in a frame, made again when its size
 * or its layers change. The front dome is made at once when there is none or it holds other
 * layers, the other one over frames when what the view sees drifted from the front one.
 *
 * @param gpu The backend
 * @param d The domes
 * @param u The uniforms of the view, dome.x set to the size while it has cloud layers
 * @param clouds Texture handles of the layers of the uniforms
 * @param size Texels along an edge
 * @param same The view was last written from the LUTs and pipelines it is written from now
 * @return The rows to make, and whether the textures were made again
 */
box_gpu_cloud_dome_plan_t box_gpu_cloud_dome_plan(
    box_gpu_t *gpu,
    box_gpu_cloud_dome_t *d,
    box_gpu_atmos_uniforms_t *u,
    const uint32_t *clouds,
    uint32_t size,
    bool same);

/** Get the uniforms of the pass that makes the rows of a plan.
 *
 * @param d The domes
 * @param plan The plan
 * @param out Receives the uniforms
 */
void box_gpu_cloud_dome_pass(
    const box_gpu_cloud_dome_t *d,
    const box_gpu_cloud_dome_plan_t *plan,
    box_gpu_atmos_uniforms_t *out);

/** Let the dome of a plan replace the front one once its last row was made.
 *
 * @param d The domes
 * @param plan The plan that was recorded
 * @param clouds Texture handles of the layers of the view
 */
void box_gpu_cloud_dome_made(
    box_gpu_cloud_dome_t *d,
    const box_gpu_cloud_dome_plan_t *plan,
    const uint32_t *clouds);

/** Write into uniforms the cloud dome their sky draw reads: the camera and the weather tiles of
 * the layers the front dome holds them from, a dome edge of 0 without one.
 *
 * @param d The domes
 * @param u The uniforms
 */
void box_gpu_cloud_dome_uniforms(
    const box_gpu_cloud_dome_t *d,
    box_gpu_atmos_uniforms_t *u);

/** Release the domes.
 *
 * @param d The domes
 */
void box_gpu_cloud_dome_fini(
    box_gpu_cloud_dome_t *d);

#endif

#endif
