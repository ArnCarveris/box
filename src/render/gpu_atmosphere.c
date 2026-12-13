/**
 * @file render/gpu_atmosphere.c
 * @brief Atmosphere passes of the webgpu backend: the LUTs of each scene, the sky view and
 * aerial perspective of each view, and the GPU time of every pass.
 *
 * Every pass is a compute dispatch of etc/shaders/atmosphere.wgsl with one shared sampler. Scene
 * LUTs build before the targets of a packet, view passes right before the forward pass, and a
 * HeightFog colored by the atmosphere gets a 2x1 in scatter color after the sky view.
 */

#include "gpu_environment.h"
#include "packet_atmosphere.h"
#include "packet_effect.h"
#include "gpu_atmosphere.h"
#include "gpu_planar.h"
#include "gpu_texture.h"

#ifdef BOX_RENDER_WGPU

/** Format of every atmosphere LUT */
#define BOX_GPU_ATMOS_FORMAT (WGPUTextureFormat_RGBA16Float)

/** Bytes of the uniform buffer of an atmosphere pass */
#define BOX_GPU_ATMOS_UNIFORMS (1024)

/** Anisotropic samples of the sampler of the cloud layers. The cloud shader splits the long
 * footprint of the grazing shell near the horizon into up to 2 taps, each of which filters a
 * footprint up to 4 times longer than wide; more samples cost more than they show */
#define BOX_GPU_ATMOS_CLOUD_ANISOTROPY (4)

/** First binding of the textures of the cloud layers in the sky draw, one per layer */
#define BOX_GPU_ATMOS_CLOUD_BINDING (9)

/** Baked cloud layers the backend keeps at most */
#define BOX_GPU_ATMOS_LIT_MAX (8)

/** Mips of a baked cloud layer at most, which caps its edge at 4096 texels */
#define BOX_GPU_ATMOS_LIT_MIPS (13)

/** Format of a baked cloud layer */
#define BOX_GPU_ATMOS_LIT_FORMAT (WGPUTextureFormat_RGBA8Unorm)

/** Cosine of the angle the light turns by before a baked cloud layer is baked again */
#define BOX_GPU_ATMOS_LIT_TURN (0.99996f)

/** Binding of the storage target of the cloud bake and its mips */
#define BOX_GPU_ATMOS_LIT_OUT (14)

/** Binding of the mip a cloud mip pass reads */
#define BOX_GPU_ATMOS_LIT_SRC (15)

/** Binding of the cloud buffer of the sky draw */
#define BOX_GPU_ATMOS_CLOUD_BUFFER (13)

/** Invocations per axis of a workgroup, along x and y */
#define BOX_GPU_ATMOS_GROUP (8)

/** A cloud layer of the sky draw, as CloudLayer in etc/shaders/atmosphere.wgsl */
typedef struct box_gpu_atmos_cloud_t {
    float plane[4];                 /**< Height above the camera, one over the size, texture
                                     *   coordinate of the camera */
    float shape[4];                 /**< Threshold, softness, density, w unused */
    float tint[4];                  /**< Linear tint, w unused */
    float tile[4];                  /**< Weather tile of the camera along X and Z, zw unused */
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
} box_gpu_atmos_uniforms_t;

_Static_assert(sizeof(box_gpu_atmos_uniforms_t) <= BOX_GPU_ATMOS_UNIFORMS,
    "the uniforms of an atmosphere pass fit its buffer");

/** The transmittance and multi scattering LUTs of the atmosphere of a scene */
typedef struct box_gpu_atmos_luts_t {
    WGPUBuffer uniforms;            /**< The medium */
    WGPUTexture transmittance;      /**< Transmittance LUT */
    WGPUTextureView transmittance_view; /**< View sampled and written */
    WGPUTexture multi;              /**< Multi scattering LUT */
    WGPUTextureView multi_view;     /**< View sampled and written */
    WGPUTexture irradiance;         /**< Sky irradiance LUT */
    WGPUTextureView irradiance_view; /**< View written */
    box_render_atmosphere_desc_t medium; /**< The medium */
    bool dirty;                     /**< Build before the next targets */
    int32_t revision;               /**< Revision of the shader of the last build, 0 for none */
    int32_t builds;                 /**< Builds of the LUTs, which the copies of the
                                     *   transmittance LUT compare */
    WGPUBuffer env_uniforms;        /**< Uniforms of the sky of the environment, NULL before the
                                     *   first one */
    WGPUTexture env_sky;            /**< Sky view LUT of the scene at its ground altitude */
    WGPUTextureView env_sky_view;   /**< View sampled and written */
    box_gpu_group_t groups[BOX_RENDER_ATMOS_PASSES]; /**< Bind group of each pass it runs */
} box_gpu_atmos_luts_t;

/** The sky view and aerial perspective of a view in a target */
typedef struct box_gpu_atmos_view_t {
    uint32_t target;                /**< Handle of the target */
    ecs_entity_t view;              /**< View entity */
    int64_t frame;                  /**< Frame of the last packet that rendered it */
    WGPUBuffer uniforms;            /**< box_gpu_atmos_uniforms_t of the view */
    WGPUTexture sky;                /**< Sky view LUT */
    WGPUTextureView sky_view;       /**< View sampled and written */
    WGPUTexture aerial;             /**< Aerial perspective volume */
    WGPUTextureView aerial_view;    /**< View sampled and written */
    WGPUTexture fog;                /**< Fog in scatter color, created on first use */
    WGPUTextureView fog_view;       /**< View sampled and written */
    int64_t fog_frame;              /**< Frame of the last packet that wrote the fog color */
    uint32_t clouds[BOX_CLOUD_LAYER_MAX]; /**< Texture handles of the cloud layers in the
                                     *   uniforms, 0 for none */
    box_gpu_atmos_uniforms_t last;  /**< Uniforms of the view written last, which the planar
                                     *   reflections copy */
    const void *luts;               /**< LUTs the sky view and aerial perspective were last
                                     *   written from, NULL before the first time */
    int32_t builds;                 /**< Builds of those LUTs then */
    int32_t revision;               /**< Revision of the shader of the pipelines then */
    bool fog_written;               /**< The fog color was written from that sky view */
    WGPUBuffer mirrors[BOX_PLANAR_REFLECTION_MAX]; /**< Uniforms of the sky of each planar
                                     *   reflection slot, created on first use */
    box_gpu_group_t groups[BOX_RENDER_ATMOS_PASSES]; /**< Bind group of each pass it runs */
    box_gpu_group_t sky_group;      /**< Bind group of its sky draw */
    WGPUTextureView lit[BOX_CLOUD_LAYER_MAX]; /**< Baked cloud layers of the uniforms, NULL
                                     *   for none */
    WGPUTexture mirror_clouds[BOX_PLANAR_REFLECTION_MAX]; /**< Cloud buffer of each planar
                                     *   reflection slot, created on use */
    WGPUTextureView mirror_cloud_views[BOX_PLANAR_REFLECTION_MAX]; /**< Their views */
    uint32_t mirror_cloud_size[BOX_PLANAR_REFLECTION_MAX][2]; /**< Their sizes */
    int64_t mirror_cloud_frame[BOX_PLANAR_REFLECTION_MAX]; /**< Frame each was written */
    box_gpu_group_t mirror_cloud_groups[BOX_PLANAR_REFLECTION_MAX]; /**< Bind group of the
                                     *   cloud pass of each */
    WGPUTexture cloud;              /**< Cloud layers at half resolution, created on use */
    WGPUTextureView cloud_view;     /**< View sampled and written */
    uint32_t cloud_width;           /**< Width of cloud in texels */
    uint32_t cloud_height;          /**< Height of cloud in texels */
    bool cloud_stale;               /**< cloud does not hold the cloud layers of the uniforms */
    box_gpu_group_t mirror_groups[BOX_PLANAR_REFLECTION_MAX]; /**< Bind group of the sky draw
                                     *   of each planar reflection slot */
} box_gpu_atmos_view_t;

/** A cloud layer baked for a light: its shape in red and the transmittance toward the light
 * in green, blue and alpha for three offsets of the coverage */
typedef struct box_gpu_atmos_lit_t {
    uint32_t source;                /**< Texture handle of the shape, 0 for a free slot */
    uint32_t serial;                /**< Serial of the image of the shape it was baked from */
    float shape[4];                 /**< Threshold, softness, density and the repeats of the
                                     *   texture in a km */
    float light[3];                 /**< Direction toward the light it was baked for */
    bool baked;                     /**< The texture holds a bake */
    int64_t used;                   /**< Clock of its last use */
    uint32_t width;                 /**< Width of the bake, that of the shape */
    uint32_t height;                /**< Height of the bake, that of the shape */
    uint32_t mip_count;             /**< Mips of the bake */
    WGPUTexture texture;            /**< The bake with its mips */
    WGPUTextureView view;           /**< View of every mip */
    WGPUTextureView mips[BOX_GPU_ATMOS_LIT_MIPS]; /**< View of each mip */
    WGPUBuffer uniforms;            /**< Uniforms of the bake */
    box_gpu_group_t bake_group;     /**< Bind group of the bake */
    box_gpu_group_t mip_groups[BOX_GPU_ATMOS_LIT_MIPS]; /**< Bind group of each mip pass */
} box_gpu_atmos_lit_t;

/** The atmosphere state of the backend */
struct box_gpu_atmos_t {
    box_gpu_atmos_lit_t lits[BOX_GPU_ATMOS_LIT_MAX]; /**< Baked cloud layers */
    int64_t lit_clock;              /**< Clock of the uses of the baked cloud layers */
    WGPUBindGroupLayout layouts[BOX_RENDER_ATMOS_PASSES]; /**< Bindings of each pass */
    WGPUPipelineLayout pipeline_layouts[BOX_RENDER_ATMOS_PASSES]; /**< Layout of each pass */
    box_gpu_compute_set_t pipelines; /**< Pipeline of each pass, revision 0 for none */
    WGPUSampler sampler;            /**< Linear clamp sampler of the LUTs */
    ecs_map_t luts;                 /**< Handle to box_gpu_atmos_luts_t */
    ecs_vec_t views;                /**< box_gpu_atmos_view_t* */
    WGPUBindGroupLayout sky_layout; /**< Bindings of the sky draw */
    WGPUPipelineLayout sky_pipeline_layout; /**< Layout of the sky draw */
    box_gpu_pipeline_set_t sky_pipelines; /**< The sky draw per color format */
    WGPUTextureView placeholder_view; /**< Volume bound by views without aerial perspective */
    WGPUTextureView placeholder_2d; /**< Cloud buffer bound by views without one */
    ecs_vec_t env_requests;         /**< box_gpu_atmos_env_request_t that wait for their render */
};

/** A request to render the sky of an atmosphere into the cubemap of an environment */
typedef struct box_gpu_atmos_env_request_t {
    uint32_t handle;                /**< Handle of the cubemap */
    box_render_atmosphere_env_t desc; /**< The LUTs, the lights and the version */
} box_gpu_atmos_env_request_t;

/** Entry points of the passes, by box_render_atmos_pass_t */
static const char *box_gpu_atmos_entries[BOX_RENDER_ATMOS_PASSES] = {
    "transmittance", "multi_scattering", "sky_view", "aerial", "fog", "sky_view", "environment",
    "irradiance", "clouds", "cloud_bake", "cloud_mip"
};

/** Create a texture the passes write and sample.
 *
 * @param gpu The backend
 * @param width Width in texels
 * @param height Height in texels
 * @param depth Depth in texels, above 1 for a 3D texture
 * @param view Receives the view of the texture
 * @return The texture
 */
static WGPUTexture box_gpu_atmos_texture(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height,
    uint32_t depth,
    WGPUTextureView *view)
{
    WGPUTextureDescriptor desc = {
        .usage = WGPUTextureUsage_StorageBinding | WGPUTextureUsage_TextureBinding |
            WGPUTextureUsage_CopySrc,
        .dimension = depth > 1 ? WGPUTextureDimension_3D : WGPUTextureDimension_2D,
        .size = { width, height, depth },
        .format = BOX_GPU_ATMOS_FORMAT,
        .mipLevelCount = 1,
        .sampleCount = 1
    };
    WGPUTexture result = wgpuDeviceCreateTexture(gpu->device, &desc);
    *view = wgpuTextureCreateView(result, NULL);

    return result;
}

/** Create a uniform buffer of an atmosphere pass.
 *
 * @param gpu The backend
 * @return The buffer
 */
static WGPUBuffer box_gpu_atmos_uniform_buffer(
    box_gpu_t *gpu)
{
    return wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
        .size = BOX_GPU_ATMOS_UNIFORMS
    });
}

/** Create the bind group layout and pipeline layout of a pass.
 *
 * Every pass binds the uniforms at 0; the passes after the transmittance sample it at 1 with the
 * sampler at 2; the sky views, the aerial perspective and the sky irradiance sample the multi
 * scattering at 3, the aerial perspective, the fog and the environment the sky view at 4.
 *
 * The 2D LUTs and the fog color are written at 5, the aerial perspective volume at 6, the
 * cubemap of an environment at 7. The environment also binds the cloud layers as the sky draw
 * does: their sampler at 8 and their textures from BOX_GPU_ATMOS_CLOUD_BINDING.
 *
 * @param gpu The backend
 * @param a The atmosphere state
 * @param pass The pass
 */
static void box_gpu_atmos_layout(
    box_gpu_t *gpu,
    box_gpu_atmos_t *a,
    box_render_atmos_pass_t pass)
{
    WGPUShaderStage comp = WGPUShaderStage_Compute;
    bool sky = pass == BOX_RENDER_ATMOS_SKY || pass == BOX_RENDER_ATMOS_SCENE_SKY;
    WGPUBindGroupLayoutEntry entries[7 + BOX_CLOUD_LAYER_MAX];
    uint32_t count = 0;
    int32_t i;
    if (pass == BOX_RENDER_ATMOS_CLOUD_BAKE || pass == BOX_RENDER_ATMOS_CLOUD_MIP) {
        entries[count ++] = box_gpu_entry_storage_texture(BOX_GPU_ATMOS_LIT_OUT, comp,
            WGPUStorageTextureAccess_WriteOnly, BOX_GPU_ATMOS_LIT_FORMAT,
            WGPUTextureViewDimension_2D);
        if (pass == BOX_RENDER_ATMOS_CLOUD_BAKE) {
            entries[count ++] = box_gpu_entry_uniform(0, comp, sizeof(box_gpu_atmos_uniforms_t));
            entries[count ++] = box_gpu_entry_sampler(8, comp, WGPUSamplerBindingType_Filtering);
            entries[count ++] = box_gpu_entry_texture(BOX_GPU_ATMOS_CLOUD_BINDING, comp,
                WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D);
        } else {
            entries[count ++] = box_gpu_entry_texture(BOX_GPU_ATMOS_LIT_SRC, comp,
                WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D);
        }

        goto create;
    }

    entries[count ++] = box_gpu_entry_uniform(0, comp, sizeof(box_gpu_atmos_uniforms_t));
    if (pass != BOX_RENDER_ATMOS_TRANSMITTANCE) {
        entries[count ++] = box_gpu_entry_texture(1, comp, WGPUTextureSampleType_Float,
            WGPUTextureViewDimension_2D);
        entries[count ++] = box_gpu_entry_sampler(2, comp, WGPUSamplerBindingType_Filtering);
    }

    if (sky || pass == BOX_RENDER_ATMOS_AERIAL || pass == BOX_RENDER_ATMOS_IRRADIANCE) {
        entries[count ++] = box_gpu_entry_texture(3, comp, WGPUTextureSampleType_Float,
            WGPUTextureViewDimension_2D);
    }

    if (pass == BOX_RENDER_ATMOS_AERIAL || pass == BOX_RENDER_ATMOS_FOG ||
        pass == BOX_RENDER_ATMOS_ENVIRONMENT || pass == BOX_RENDER_ATMOS_CLOUDS)
    {
        entries[count ++] = box_gpu_entry_texture(4, comp, WGPUTextureSampleType_Float,
            WGPUTextureViewDimension_2D);
    }

    if (pass == BOX_RENDER_ATMOS_ENVIRONMENT) {
        entries[count ++] = box_gpu_entry_storage_texture(7, comp,
            WGPUStorageTextureAccess_WriteOnly, BOX_GPU_ENVIRONMENT_FORMAT,
            WGPUTextureViewDimension_2DArray);
        entries[count ++] = box_gpu_entry_sampler(8, comp, WGPUSamplerBindingType_Filtering);
        for (i = 0; i < BOX_CLOUD_LAYER_MAX; i ++) {
            entries[count ++] = box_gpu_entry_texture(
                (uint32_t)(BOX_GPU_ATMOS_CLOUD_BINDING + i), comp, WGPUTextureSampleType_Float,
                WGPUTextureViewDimension_2D);
        }
    } else if (pass == BOX_RENDER_ATMOS_AERIAL) {
        entries[count ++] = box_gpu_entry_storage_texture(6, comp,
            WGPUStorageTextureAccess_WriteOnly, BOX_GPU_ATMOS_FORMAT, WGPUTextureViewDimension_3D);
    } else {
        entries[count ++] = box_gpu_entry_storage_texture(5, comp,
            WGPUStorageTextureAccess_WriteOnly, BOX_GPU_ATMOS_FORMAT, WGPUTextureViewDimension_2D);
    }

    if (pass == BOX_RENDER_ATMOS_CLOUDS) {
        entries[count ++] = box_gpu_entry_sampler(8, comp, WGPUSamplerBindingType_Filtering);
        for (i = 0; i < BOX_CLOUD_LAYER_MAX; i ++) {
            entries[count ++] = box_gpu_entry_texture(
                (uint32_t)(BOX_GPU_ATMOS_CLOUD_BINDING + i), comp, WGPUTextureSampleType_Float,
                WGPUTextureViewDimension_2D);
        }
    }

create:
    a->layouts[pass] = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = count, .entries = entries });
    a->pipeline_layouts[pass] = box_gpu_pipeline_layout1(gpu, a->layouts[pass]);
}

/** Create the bind group layout and pipeline layout of the sky draw: the uniforms of the view
 * at 0, the transmittance LUT of the sun disk at 1, the sampler at 2 and the sky view LUT at 4,
 * as the aerial perspective pass binds them.
 *
 * The cloud layers add their repeating sampler at 8 and their textures from
 * BOX_GPU_ATMOS_CLOUD_BINDING.
 *
 * @param gpu The backend
 * @param a The atmosphere state
 */
static void box_gpu_atmos_sky_layout(
    box_gpu_t *gpu,
    box_gpu_atmos_t *a)
{
    WGPUShaderStage frag = WGPUShaderStage_Fragment;
    WGPUBindGroupLayoutEntry entries[6 + BOX_CLOUD_LAYER_MAX] = {
        box_gpu_entry_uniform(0, frag, sizeof(box_gpu_atmos_uniforms_t)),
        box_gpu_entry_texture(1, frag, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D),
        box_gpu_entry_sampler(2, frag, WGPUSamplerBindingType_Filtering),
        box_gpu_entry_texture(4, frag, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D),
        box_gpu_entry_sampler(8, frag, WGPUSamplerBindingType_Filtering)
    };
    int32_t i;
    for (i = 0; i < BOX_CLOUD_LAYER_MAX; i ++) {
        entries[5 + i] = box_gpu_entry_texture((uint32_t)(BOX_GPU_ATMOS_CLOUD_BINDING + i), frag,
            WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D);
    }

    entries[5 + BOX_CLOUD_LAYER_MAX] = box_gpu_entry_texture(BOX_GPU_ATMOS_CLOUD_BUFFER, frag,
        WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D);
    a->sky_layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 6 + BOX_CLOUD_LAYER_MAX,
            .entries = entries });
    a->sky_pipeline_layout = box_gpu_pipeline_layout1(gpu, a->sky_layout);
}

void box_gpu_atmosphere_init(
    box_gpu_t *gpu)
{
    box_gpu_atmos_t *a = ecs_os_calloc_t(box_gpu_atmos_t);
    int32_t i;
    for (i = 0; i < BOX_RENDER_ATMOS_PASSES; i ++) {
        box_gpu_atmos_layout(gpu, a, (box_render_atmos_pass_t)i);
    }

    a->sampler = box_gpu_sampler(gpu, &(WGPUSamplerDescriptor){
        .addressModeU = WGPUAddressMode_ClampToEdge,
        .addressModeV = WGPUAddressMode_ClampToEdge,
        .addressModeW = WGPUAddressMode_ClampToEdge,
        .magFilter = WGPUFilterMode_Linear,
        .minFilter = WGPUFilterMode_Linear,
        .mipmapFilter = WGPUMipmapFilterMode_Nearest,
        .lodMaxClamp = 32,
        .maxAnisotropy = 1
    });
    ecs_map_init(&a->luts, NULL);
    ecs_vec_init_t(NULL, &a->views, box_gpu_atmos_view_t*, 0);
    ecs_vec_init_t(NULL, &a->env_requests, box_gpu_atmos_env_request_t, 0);
    box_gpu_atmos_sky_layout(gpu, a);
    a->placeholder_view = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = BOX_GPU_ATMOS_FORMAT,
        .dimension = WGPUTextureViewDimension_3D
    });
    a->placeholder_2d = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = BOX_GPU_ATMOS_FORMAT,
        .dimension = WGPUTextureViewDimension_2D
    });
    gpu->atmosphere = a;
}

/** Release the LUTs of a scene.
 *
 * @param gpu The backend
 * @param l The LUTs
 */
static void box_gpu_atmos_luts_free(
    box_gpu_t *gpu,
    box_gpu_atmos_luts_t *l)
{
    box_gpu_texture_release(&l->transmittance, &l->transmittance_view);
    box_gpu_texture_release(&l->multi, &l->multi_view);
    box_gpu_texture_release(&l->irradiance, &l->irradiance_view);
    box_gpu_texture_release(&l->env_sky, &l->env_sky_view);
    BOX_GPU_RELEASE(l->env_uniforms, wgpuBufferRelease);
    for (int32_t i = 0; i < BOX_RENDER_ATMOS_PASSES; i ++) {
        box_gpu_group_release(&l->groups[i]);
    }

    wgpuBufferRelease(l->uniforms);
    ecs_os_free(l);
    gpu->pending.atmosphere_luts --;
}

/** Release the sky view and aerial perspective of a view.
 *
 * @param gpu The backend
 * @param v The view state
 */
static void box_gpu_atmos_view_free(
    box_gpu_t *gpu,
    box_gpu_atmos_view_t *v)
{
    box_gpu_texture_release(&v->sky, &v->sky_view);
    box_gpu_texture_release(&v->aerial, &v->aerial_view);
    box_gpu_texture_release(&v->fog, &v->fog_view);
    box_gpu_texture_release(&v->cloud, &v->cloud_view);
    for (int32_t i = 0; i < BOX_PLANAR_REFLECTION_MAX; i ++) {
        box_gpu_texture_release(&v->mirror_clouds[i], &v->mirror_cloud_views[i]);
        box_gpu_group_release(&v->mirror_cloud_groups[i]);
    }

    wgpuBufferRelease(v->uniforms);
    for (int32_t i = 0; i < BOX_PLANAR_REFLECTION_MAX; i ++) {
        BOX_GPU_RELEASE(v->mirrors[i], wgpuBufferRelease);
        box_gpu_group_release(&v->mirror_groups[i]);
    }

    for (int32_t i = 0; i < BOX_RENDER_ATMOS_PASSES; i ++) {
        box_gpu_group_release(&v->groups[i]);
    }

    box_gpu_group_release(&v->sky_group);

    ecs_os_free(v);
    gpu->pending.atmosphere_views --;
}

/** Release the texture, the views and the bind groups of a baked cloud layer.
 *
 * @param e The baked layer
 */
static void box_gpu_atmos_lit_release(
    box_gpu_atmos_lit_t *e)
{
    uint32_t m;
    for (m = 0; m < BOX_GPU_ATMOS_LIT_MIPS; m ++) {
        if (e->mips[m]) {
            wgpuTextureViewRelease(e->mips[m]);
            e->mips[m] = NULL;
        }

        box_gpu_group_release(&e->mip_groups[m]);
    }

    box_gpu_group_release(&e->bake_group);
    box_gpu_texture_release(&e->texture, &e->view);
    e->mip_count = 0;
    e->width = 0;
    e->height = 0;
}

void box_gpu_atmosphere_fini(
    box_gpu_t *gpu)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    int32_t i;
    if (!a) {
        goto done;
    }

    ecs_map_iter_t it = ecs_map_iter(&a->luts);
    while (ecs_map_next(&it)) {
        box_gpu_atmos_luts_free(gpu, ecs_map_ptr(&it));
    }

    for (i = 0; i < ecs_vec_count(&a->views); i ++) {
        box_gpu_atmos_view_free(gpu, *ecs_vec_get_t(&a->views, box_gpu_atmos_view_t*, i));
    }

    box_gpu_compute_set_release(&a->pipelines);
    for (i = 0; i < BOX_RENDER_ATMOS_PASSES; i ++) {
        wgpuPipelineLayoutRelease(a->pipeline_layouts[i]);
        wgpuBindGroupLayoutRelease(a->layouts[i]);
    }

    for (i = 0; i < BOX_GPU_ATMOS_LIT_MAX; i ++) {
        box_gpu_atmos_lit_release(&a->lits[i]);
        if (a->lits[i].uniforms) {
            wgpuBufferRelease(a->lits[i].uniforms);
        }
    }

    box_gpu_pipeline_set_fini(&a->sky_pipelines);
    wgpuPipelineLayoutRelease(a->sky_pipeline_layout);
    wgpuBindGroupLayoutRelease(a->sky_layout);
    ecs_map_fini(&a->luts);
    ecs_vec_fini_t(NULL, &a->views, box_gpu_atmos_view_t*);
    ecs_vec_fini_t(NULL, &a->env_requests, box_gpu_atmos_env_request_t);
    ecs_os_free(a);
    gpu->atmosphere = NULL;
done:
    return;
}

void box_gpu_atmosphere_apply(
    box_gpu_t *gpu,
    box_render_resource_op_t op,
    uint32_t handle,
    const box_render_atmosphere_desc_t *desc)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    box_gpu_atmos_luts_t *l = a
        ? ecs_map_get_deref(&a->luts, box_gpu_atmos_luts_t, handle)
        : NULL;
    box_gpu_atmos_uniforms_t u;
    if (!a) {
        goto done;
    }

    if (op == BOX_RENDER_DESTROY || !desc) {
        if (l) {
            box_gpu_atmos_luts_free(gpu, l);
            ecs_map_remove(&a->luts, handle);
        }

        goto done;
    }

    if (!l) {
        l = ecs_os_calloc_t(box_gpu_atmos_luts_t);
        l->uniforms = box_gpu_atmos_uniform_buffer(gpu);
        l->transmittance = box_gpu_atmos_texture(gpu, BOX_RENDER_ATMOS_TRANSMITTANCE_WIDTH,
            BOX_RENDER_ATMOS_TRANSMITTANCE_HEIGHT, 1, &l->transmittance_view);
        l->multi = box_gpu_atmos_texture(gpu, BOX_RENDER_ATMOS_MULTI_WIDTH,
            BOX_RENDER_ATMOS_MULTI_HEIGHT, 1, &l->multi_view);
        l->irradiance = box_gpu_atmos_texture(gpu, BOX_RENDER_ATMOS_IRRADIANCE_WIDTH,
            BOX_RENDER_ATMOS_IRRADIANCE_HEIGHT, 1, &l->irradiance_view);
        ecs_map_insert_ptr(&a->luts, handle, l);
        gpu->pending.atmosphere_luts ++;
    }

    ecs_os_memset_t(&u, 0, box_gpu_atmos_uniforms_t);
    u.medium = *desc;
    l->medium = *desc;
    l->dirty = true;
    box_gpu_queue_write_buffer(gpu->queue, l->uniforms, 0, &u, sizeof(u));
done:
    return;
}

/** Get the pipelines of the passes, created again when the atmosphere shader was recompiled;
 * the previous ones stay until every new one exists.
 *
 * @param gpu The backend
 * @param a The atmosphere state
 * @return Whether every pipeline exists
 */
static bool box_gpu_atmos_pipelines(
    box_gpu_t *gpu,
    box_gpu_atmos_t *a)
{
    box_gpu_compute_entry_t entries[BOX_RENDER_ATMOS_PASSES];
    int32_t i;
    for (i = 0; i < BOX_RENDER_ATMOS_PASSES; i ++) {
        entries[i] = (box_gpu_compute_entry_t){ a->pipeline_layouts[i], box_gpu_atmos_entries[i] };
    }

    return box_gpu_compute_set_update(gpu, &a->pipelines, BOX_RENDER_SHADER_ATMOSPHERE, entries,
        BOX_RENDER_ATMOS_PASSES);
}

/** Begin a compute pass of the atmosphere, whose GPU time the profile adds to the time of its
 * kind of pass.
 *
 * @param gpu The backend
 * @param a The atmosphere state
 * @param encoder The encoder
 * @param pass The pass
 * @return The compute pass, with the pipeline of the pass set
 */
static WGPUComputePassEncoder box_gpu_atmos_begin(
    box_gpu_t *gpu,
    box_gpu_atmos_t *a,
    WGPUCommandEncoder encoder,
    box_render_atmos_pass_t pass)
{
    box_gpu_profile_sum(gpu, &gpu->pending.atmosphere_ns[pass],
        &gpu->pending.atmosphere_passes[pass]);
    WGPUComputePassEncoder result = box_gpu_compute_pass(gpu, encoder, NULL, "atmosphere");
    box_gpu_compute_bind_pipeline(result, box_gpu_compute_set_pipeline(&a->pipelines, pass));

    return result;
}

/** Record one dispatch of an atmosphere pass over a texture, a workgroup per 8x8 texels.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param pass The pass
 * @param groups Slots of the bind groups of the passes of the LUTs or view it runs for
 * @param entries The bindings of the pass
 * @param count Number of bindings
 * @param width Texels along x
 * @param height Texels along y
 * @param depth Texels along z
 */
static void box_gpu_atmos_dispatch(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    box_render_atmos_pass_t pass,
    box_gpu_group_t *groups,
    const WGPUBindGroupEntry *entries,
    int32_t count,
    uint32_t width,
    uint32_t height,
    uint32_t depth)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    WGPUBindGroup group = box_gpu_group_get(gpu, &groups[pass], a->layouts[pass], entries,
        count);
    WGPUComputePassEncoder cp = box_gpu_atmos_begin(gpu, a, encoder, pass);
    box_gpu_compute_bind_group(cp, 0, group, 0, NULL);
    box_gpu_compute_dispatch(cp,
        (width + BOX_GPU_ATMOS_GROUP - 1) / BOX_GPU_ATMOS_GROUP,
        (height + BOX_GPU_ATMOS_GROUP - 1) / BOX_GPU_ATMOS_GROUP, depth);
    box_gpu_compute_pass_end(cp);
}

/** Record the transmittance, then the multi scattering and then the sky irradiance LUT of a
 * scene.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param l The LUTs
 */
static void box_gpu_atmos_build(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    box_gpu_atmos_luts_t *l)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    uint64_t size = sizeof(box_gpu_atmos_uniforms_t);
    WGPUBindGroupEntry transmittance[2] = {
        { .binding = 0, .buffer = l->uniforms, .size = size },
        { .binding = 5, .textureView = l->transmittance_view }
    };
    WGPUBindGroupEntry multi[4] = {
        { .binding = 0, .buffer = l->uniforms, .size = size },
        { .binding = 1, .textureView = l->transmittance_view },
        { .binding = 2, .sampler = a->sampler },
        { .binding = 5, .textureView = l->multi_view }
    };
    WGPUBindGroupEntry irradiance[5] = {
        { .binding = 0, .buffer = l->uniforms, .size = size },
        { .binding = 1, .textureView = l->transmittance_view },
        { .binding = 2, .sampler = a->sampler },
        { .binding = 3, .textureView = l->multi_view },
        { .binding = 5, .textureView = l->irradiance_view }
    };
    box_gpu_atmos_dispatch(gpu, encoder, BOX_RENDER_ATMOS_TRANSMITTANCE, l->groups,
        transmittance, 2, BOX_RENDER_ATMOS_TRANSMITTANCE_WIDTH,
        BOX_RENDER_ATMOS_TRANSMITTANCE_HEIGHT, 1);
    box_gpu_atmos_dispatch(gpu, encoder, BOX_RENDER_ATMOS_MULTI, l->groups, multi, 4,
        BOX_RENDER_ATMOS_MULTI_WIDTH, BOX_RENDER_ATMOS_MULTI_HEIGHT, 1);
    box_gpu_atmos_dispatch(gpu, encoder, BOX_RENDER_ATMOS_IRRADIANCE, l->groups, irradiance, 5,
        BOX_RENDER_ATMOS_IRRADIANCE_WIDTH, BOX_RENDER_ATMOS_IRRADIANCE_HEIGHT, 1);
    l->dirty = false;
    l->revision = a->pipelines.revision;
    l->builds ++;
    gpu->pending.atmosphere_builds ++;
}

void box_gpu_atmosphere_build(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    WGPUCommandEncoder encoder = NULL;
    (void)packet;
    if (!a) {
        goto done;
    }

    if (!ecs_map_count(&a->luts) || !box_gpu_atmos_pipelines(gpu, a)) {
        goto done;
    }

    ecs_map_iter_t it = ecs_map_iter(&a->luts);
    while (ecs_map_next(&it)) {
        box_gpu_atmos_luts_t *l = ecs_map_ptr(&it);
        if (!l->dirty && l->revision == a->pipelines.revision) {
            continue;
        }

        if (!encoder) {
            encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
        }

        box_gpu_atmos_build(gpu, encoder, l);
    }

    if (encoder) {
        box_gpu_submit(gpu, encoder);
    }

done:
    return;
}

/** Write cloud layers into the uniforms of a pass: those whose texture the backend has, in
 * their order, and remember their textures for the bindings.
 *
 * @param gpu The backend
 * @param layers The layers
 * @param count Layers in layers
 * @param km_per_unit Kilometers in a world unit
 * @param u The uniforms
 * @param textures Receives the texture handles of the layers in the uniforms, 0 for none
 */
static void box_gpu_atmos_cloud_layers(
    box_gpu_t *gpu,
    const box_render_cloud_layer_t *layers,
    int32_t count,
    float km_per_unit,
    box_gpu_atmos_uniforms_t *u,
    uint32_t *textures)
{
    int32_t i, written = 0;
    ecs_os_memset_n(textures, 0, uint32_t, BOX_CLOUD_LAYER_MAX);
    for (i = 0; i < count && i < BOX_CLOUD_LAYER_MAX; i ++) {
        const box_render_cloud_layer_t *l = &layers[i];
        if (!box_gpu_texture_cookie(gpu, l->texture)) {
            continue;
        }

        box_gpu_atmos_cloud_t *c = &u->cloud_layers[written];
        c->plane[0] = l->height;
        c->plane[1] = l->inv_size;
        c->plane[2] = l->origin[0];
        c->plane[3] = l->origin[1];
        c->shape[0] = l->threshold;
        c->shape[1] = l->softness;
        c->shape[2] = l->density;
        glm_vec3_copy(ECS_CONST_CAST(float*, l->tint), c->tint);
        c->tile[0] = (float)l->tile[0];
        c->tile[1] = (float)l->tile[1];
        textures[written ++] = l->texture;
    }

    u->clouds[0] = (float)written;
    u->clouds[1] = km_per_unit;
}

/** Bind the sampler and the baked cloud layers of a pass, a placeholder for a layer without
 * one.
 *
 * @param gpu The backend
 * @param views Views of the baked layers, NULL for none
 * @param entries Receive 1 + BOX_CLOUD_LAYER_MAX bindings
 */
static void box_gpu_atmos_lit_bindings(
    box_gpu_t *gpu,
    WGPUTextureView const *views,
    WGPUBindGroupEntry *entries)
{
    int32_t i;
    entries[0] = (WGPUBindGroupEntry){ .binding = 8,
        .sampler = box_gpu_texture_sampler(gpu, WrapRepeat, BOX_GPU_ATMOS_CLOUD_ANISOTROPY) };
    for (i = 0; i < BOX_CLOUD_LAYER_MAX; i ++) {
        entries[1 + i] = (WGPUBindGroupEntry){
            .binding = (uint32_t)(BOX_GPU_ATMOS_CLOUD_BINDING + i),
            .textureView = views[i] ? views[i] : gpu->no_cookie->linear
        };
    }
}

/** Get the direction the clouds are baked for: toward the sun, or toward the moon while the
 * sun is below the horizon and the moon above it.
 *
 * @param u The uniforms
 * @param out Receives the direction
 */
static void box_gpu_atmos_lit_light(
    const box_gpu_atmos_uniforms_t *u,
    float *out)
{
    const float *l = u->sun[1] < -0.05f && u->moon[1] > u->sun[1] ? u->moon : u->sun;
    glm_vec3_copy(ECS_CONST_CAST(float*, l), out);
}

/** Create the texture and the views of a baked cloud layer the size of its shape, released
 * first when it has another size.
 *
 * @param gpu The backend
 * @param e The baked layer
 * @param width Width of the shape
 * @param height Height of the shape
 */
static void box_gpu_atmos_lit_create(
    box_gpu_t *gpu,
    box_gpu_atmos_lit_t *e,
    uint32_t width,
    uint32_t height)
{
    uint32_t m, edge = width > height ? width : height;
    if (e->texture && e->width == width && e->height == height) {
        goto done;
    }

    box_gpu_atmos_lit_release(e);
    e->width = width;
    e->height = height;
    e->mip_count = 1;
    while ((edge >> e->mip_count) && e->mip_count < BOX_GPU_ATMOS_LIT_MIPS) {
        e->mip_count ++;
    }

    e->texture = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_StorageBinding | WGPUTextureUsage_TextureBinding,
        .dimension = WGPUTextureDimension_2D,
        .size = { width, height, 1 },
        .format = BOX_GPU_ATMOS_LIT_FORMAT,
        .mipLevelCount = e->mip_count,
        .sampleCount = 1
    });
    e->view = wgpuTextureCreateView(e->texture, NULL);
    for (m = 0; m < e->mip_count; m ++) {
        e->mips[m] = wgpuTextureCreateView(e->texture, &(WGPUTextureViewDescriptor){
            .format = BOX_GPU_ATMOS_LIT_FORMAT,
            .dimension = WGPUTextureViewDimension_2D,
            .baseMipLevel = m,
            .mipLevelCount = 1,
            .baseArrayLayer = 0,
            .arrayLayerCount = 1,
            .aspect = WGPUTextureAspect_All
        });
    }

    if (!e->uniforms) {
        e->uniforms = box_gpu_atmos_uniform_buffer(gpu);
    }

done:
    return;
}

/** Record the bake of a cloud layer for a light and the mips of the bake.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param e The baked layer
 * @param source View of the shape
 */
static void box_gpu_atmos_lit_bake(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    box_gpu_atmos_lit_t *e,
    WGPUTextureView source)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    box_gpu_atmos_uniforms_t u;
    uint32_t m, width = e->width, height = e->height;
    ecs_os_memset_t(&u, 0, box_gpu_atmos_uniforms_t);
    glm_vec3_copy(e->light, u.sun);
    u.cloud_layers[0].plane[1] = e->shape[3];
    u.cloud_layers[0].shape[0] = e->shape[0];
    u.cloud_layers[0].shape[1] = e->shape[1];
    u.cloud_layers[0].shape[2] = e->shape[2];
    box_gpu_queue_write_buffer(gpu->queue, e->uniforms, 0, &u, sizeof(u));

    WGPUBindGroupEntry bake[4] = {
        { .binding = BOX_GPU_ATMOS_LIT_OUT, .textureView = e->mips[0] },
        { .binding = 0, .buffer = e->uniforms, .size = sizeof(box_gpu_atmos_uniforms_t) },
        { .binding = 8, .sampler = box_gpu_texture_sampler(gpu, WrapRepeat, 1) },
        { .binding = BOX_GPU_ATMOS_CLOUD_BINDING, .textureView = source }
    };
    WGPUBindGroup group = box_gpu_group_get(gpu, &e->bake_group,
        a->layouts[BOX_RENDER_ATMOS_CLOUD_BAKE], bake, 4);
    WGPUComputePassEncoder cp = box_gpu_atmos_begin(gpu, a, encoder,
        BOX_RENDER_ATMOS_CLOUD_BAKE);
    box_gpu_compute_bind_group(cp, 0, group, 0, NULL);
    box_gpu_compute_dispatch(cp, (width + BOX_GPU_ATMOS_GROUP - 1) / BOX_GPU_ATMOS_GROUP,
        (height + BOX_GPU_ATMOS_GROUP - 1) / BOX_GPU_ATMOS_GROUP, 1);
    box_gpu_compute_bind_pipeline(cp,
        box_gpu_compute_set_pipeline(&a->pipelines, BOX_RENDER_ATMOS_CLOUD_MIP));
    for (m = 1; m < e->mip_count; m ++) {
        width = width > 1 ? width >> 1 : 1;
        height = height > 1 ? height >> 1 : 1;
        WGPUBindGroupEntry mip[2] = {
            { .binding = BOX_GPU_ATMOS_LIT_OUT, .textureView = e->mips[m] },
            { .binding = BOX_GPU_ATMOS_LIT_SRC, .textureView = e->mips[m - 1] }
        };
        WGPUBindGroup mg = box_gpu_group_get(gpu, &e->mip_groups[m],
            a->layouts[BOX_RENDER_ATMOS_CLOUD_MIP], mip, 2);
        box_gpu_compute_bind_group(cp, 0, mg, 0, NULL);
        box_gpu_compute_dispatch(cp, (width + BOX_GPU_ATMOS_GROUP - 1) / BOX_GPU_ATMOS_GROUP,
            (height + BOX_GPU_ATMOS_GROUP - 1) / BOX_GPU_ATMOS_GROUP, 1);
    }

    box_gpu_compute_pass_end(cp);
}

/** Get the bake of a cloud layer for a light, baked again when its shape or the image of its
 * texture changed or the light turned by more than BOX_GPU_ATMOS_LIT_TURN.
 *
 * @param gpu The backend
 * @param encoder The encoder the bake is recorded in
 * @param c The layer in the uniforms
 * @param km_per_unit Kilometers in a world unit
 * @param source Texture handle of its shape
 * @param light Direction toward the light
 * @return View of the bake, NULL without the shape
 */
static WGPUTextureView box_gpu_atmos_lit(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_gpu_atmos_cloud_t *c,
    float km_per_unit,
    uint32_t source,
    const float *light)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    WGPUTextureView view = source ? box_gpu_texture_cookie(gpu, source) : NULL;
    const box_gpu_texture_t *tex = view ? box_gpu_texture_get(gpu, source) : NULL;
    uint32_t serial = tex ? box_gpu_texture_serial(gpu, source) : 0;
    WGPUTextureView result = NULL;
    float shape[4] = { c->shape[0], c->shape[1], c->shape[2],
        km_per_unit > 0 ? c->plane[1] / km_per_unit : 0 };
    box_gpu_atmos_lit_t *e = NULL, *oldest = NULL;
    int32_t i;
    if (!tex || !tex->width || !tex->height) {
        goto done;
    }

    for (i = 0; i < BOX_GPU_ATMOS_LIT_MAX && !e; i ++) {
        box_gpu_atmos_lit_t *it = &a->lits[i];
        if (it->source == source && !ecs_os_memcmp(it->shape, shape, sizeof(shape))) {
            e = it;
        } else if (!oldest || it->used < oldest->used) {
            oldest = it;
        }
    }

    if (!e) {
        e = oldest;
        e->source = source;
        ecs_os_memcpy_n(e->shape, shape, float, 4);
        e->baked = false;
    }

    if (e->width != tex->width || e->height != tex->height) {
        box_gpu_atmos_lit_create(gpu, e, tex->width, tex->height);
        e->baked = false;
    }

    if (!e->baked || e->serial != serial || glm_vec3_dot(e->light,
        ECS_CONST_CAST(float*, light)) < BOX_GPU_ATMOS_LIT_TURN)
    {
        glm_vec3_copy(ECS_CONST_CAST(float*, light), e->light);
        e->serial = serial;
        e->baked = true;
        box_gpu_atmos_lit_bake(gpu, encoder, e, view);
    }

    e->used = ++ a->lit_clock;
    result = e->view;
done:
    return result;
}

/** Get the baked cloud layers of uniforms.
 *
 * @param gpu The backend
 * @param encoder The encoder bakes are recorded in
 * @param u The uniforms
 * @param textures Texture handles of the layers in the uniforms
 * @param out Receives a view per layer, NULL for none
 */
static void box_gpu_atmos_lits(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_gpu_atmos_uniforms_t *u,
    const uint32_t *textures,
    WGPUTextureView *out)
{
    float light[3];
    int32_t i;
    box_gpu_atmos_lit_light(u, light);
    for (i = 0; i < BOX_CLOUD_LAYER_MAX; i ++) {
        out[i] = NULL;
        if (!textures[i]) {
            continue;
        }

        out[i] = box_gpu_atmos_lit(gpu, encoder, &u->cloud_layers[i], u->clouds[1],
            textures[i], light);
    }
}

void box_gpu_atmosphere_environment_apply(
    box_gpu_t *gpu,
    uint32_t handle,
    const box_render_atmosphere_env_t *desc)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    int32_t i;
    if (!a) {
        goto done;
    }

    for (i = ecs_vec_count(&a->env_requests) - 1; i >= 0; i --) {
        if (ecs_vec_get_t(&a->env_requests, box_gpu_atmos_env_request_t, i)->handle == handle) {
            ecs_vec_remove_t(&a->env_requests, box_gpu_atmos_env_request_t, i);
        }
    }

    if (desc) {
        *ecs_vec_append_t(NULL, &a->env_requests, box_gpu_atmos_env_request_t) =
            (box_gpu_atmos_env_request_t){ .handle = handle, .desc = *desc };
    }

done:
    return;
}

/** Test whether LUTs are built with the current pipelines.
 *
 * @param a The atmosphere state
 * @param l The LUTs, NULL when there are none
 * @return Whether the LUTs exist and are built
 */
static bool box_gpu_atmos_luts_built(
    const box_gpu_atmos_t *a,
    const box_gpu_atmos_luts_t *l)
{
    return l && !l->dirty && a->pipelines.revision && l->revision == a->pipelines.revision;
}

/** Get the LUTs of an atmosphere when they are built with the current pipelines.
 *
 * @param a The atmosphere state, NULL without one
 * @param handle Handle of the atmosphere, 0 for none
 * @return The LUTs, NULL when they are not built
 */
static box_gpu_atmos_luts_t* box_gpu_atmos_luts_ready(
    const box_gpu_atmos_t *a,
    uint32_t handle)
{
    box_gpu_atmos_luts_t *result = a && handle
        ? ecs_map_get_deref(&a->luts, box_gpu_atmos_luts_t, handle)
        : NULL;
    if (!box_gpu_atmos_luts_built(a, result)) {
        result = NULL;
    }

    return result;
}

/** Record the sky view LUT of a scene at its ground altitude and mip 0 of the cubemap of an
 * environment from it. The uniforms are written at once, so the commands are submitted
 * before the next request of the LUTs is recorded.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param l The LUTs of the scene, built with the current pipelines
 * @param in The request
 * @param target The target of the cubemap
 * @param res Face edge of the cubemap in texels
 */
static void box_gpu_atmos_env_record(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    box_gpu_atmos_luts_t *l,
    const box_render_atmosphere_env_t *in,
    WGPUTextureView target,
    uint32_t res)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    uint64_t size = sizeof(box_gpu_atmos_uniforms_t);
    box_gpu_atmos_uniforms_t u;
    if (!l->env_uniforms) {
        l->env_uniforms = box_gpu_atmos_uniform_buffer(gpu);
        l->env_sky = box_gpu_atmos_texture(gpu, BOX_RENDER_ATMOS_SKY_WIDTH,
            BOX_RENDER_ATMOS_SKY_HEIGHT, 1, &l->env_sky_view);
    }

    ecs_os_memset_t(&u, 0, box_gpu_atmos_uniforms_t);
    u.medium = l->medium;
    ecs_os_memcpy_n(u.sun, in->sun, float, 4);
    ecs_os_memcpy_n(u.sun_color, in->sun_color, float, 4);
    ecs_os_memcpy_n(u.moon, in->moon, float, 4);
    ecs_os_memcpy_n(u.moon_color, in->moon_color, float, 4);
    ecs_os_memcpy_n(u.night, in->night, float, 4);
    u.view[0] = in->altitude;
    u.view[1] = in->mie_anisotropy;
    u.view[3] = in->aerial_intensity;
    uint32_t clouds[BOX_CLOUD_LAYER_MAX];
    box_gpu_atmos_cloud_layers(gpu, in->clouds, in->cloud_count, in->km_per_unit, &u, clouds);
    box_gpu_queue_write_buffer(gpu->queue, l->env_uniforms, 0, &u, sizeof(u));

    WGPUBindGroupEntry sky[5] = {
        { .binding = 0, .buffer = l->env_uniforms, .size = size },
        { .binding = 1, .textureView = l->transmittance_view },
        { .binding = 2, .sampler = a->sampler },
        { .binding = 3, .textureView = l->multi_view },
        { .binding = 5, .textureView = l->env_sky_view }
    };
    WGPUBindGroupEntry cube[6 + BOX_CLOUD_LAYER_MAX] = {
        { .binding = 0, .buffer = l->env_uniforms, .size = size },
        { .binding = 1, .textureView = l->transmittance_view },
        { .binding = 2, .sampler = a->sampler },
        { .binding = 4, .textureView = l->env_sky_view },
        { .binding = 7, .textureView = target }
    };
    WGPUTextureView lit[BOX_CLOUD_LAYER_MAX];
    box_gpu_atmos_lits(gpu, encoder, &u, clouds, lit);
    box_gpu_atmos_lit_bindings(gpu, lit, &cube[5]);
    box_gpu_atmos_dispatch(gpu, encoder, BOX_RENDER_ATMOS_SCENE_SKY, l->groups, sky, 5,
        BOX_RENDER_ATMOS_SKY_WIDTH, BOX_RENDER_ATMOS_SKY_HEIGHT, 1);
    box_gpu_atmos_dispatch(gpu, encoder, BOX_RENDER_ATMOS_ENVIRONMENT, l->groups, cube,
        6 + BOX_CLOUD_LAYER_MAX, res, res, 6);
}

void box_gpu_atmosphere_environment(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    bool ready = false;
    int32_t i;
    (void)packet;
    if (!a || !ecs_vec_count(&a->env_requests)) {
        goto done;
    }

    ready = box_gpu_atmos_pipelines(gpu, a) && box_gpu_environment_ready(gpu);
    for (i = ecs_vec_count(&a->env_requests) - 1; i >= 0; i --) {
        box_gpu_atmos_env_request_t *r = ecs_vec_get_t(
            &a->env_requests, box_gpu_atmos_env_request_t, i);
        box_gpu_atmos_luts_t *l = ecs_map_get_deref(
            &a->luts, box_gpu_atmos_luts_t, r->desc.atmosphere);
        uint32_t res = 0;
        WGPUTextureView target = box_gpu_environment_target(gpu, r->handle, &res);
        bool built = box_gpu_atmos_luts_built(a, l);
        if (target && l && (!ready || !built)) {
            continue;
        }

        if (target && l) {
            WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
            box_gpu_atmos_env_record(gpu, encoder, l, &r->desc, target, res);
            box_gpu_submit(gpu, encoder);
            box_gpu_environment_written(gpu, r->handle, r->desc.version);
        }

        ecs_vec_remove_t(&a->env_requests, box_gpu_atmos_env_request_t, i);
    }

done:
    return;
}

/** Find the sky view and aerial perspective of a view in a target.
 *
 * @param a The atmosphere state
 * @param t The target
 * @param v The view
 * @return The state, NULL when the view has none in the target
 */
static box_gpu_atmos_view_t* box_gpu_atmos_view_find(
    const box_gpu_atmos_t *a,
    const box_gpu_target_t *t,
    const box_render_view_t *v)
{
    box_gpu_atmos_view_t *result = NULL;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&a->views); i ++) {
        box_gpu_atmos_view_t *s = *ecs_vec_get_t(&a->views, box_gpu_atmos_view_t*, i);
        if (s->target == t->handle && s->view == v->view) {
            result = s;
            break;
        }
    }

    return result;
}

bool box_gpu_atmosphere_luts(
    box_gpu_t *gpu,
    uint32_t handle,
    WGPUTextureView *transmittance,
    WGPUTextureView *multi,
    WGPUSampler *sampler)
{
    const box_gpu_atmos_t *a = gpu->atmosphere;
    const box_gpu_atmos_luts_t *l = box_gpu_atmos_luts_ready(a, handle);
    bool result = l != NULL;
    if (result) {
        *transmittance = l->transmittance_view;
        *multi = l->multi_view;
        *sampler = a->sampler;
    }

    return result;
}

bool box_gpu_atmosphere_transmittance(
    box_gpu_t *gpu,
    uint32_t handle,
    WGPUTexture *texture,
    WGPUTexture *irradiance,
    int32_t *builds)
{
    const box_gpu_atmos_t *a = gpu->atmosphere;
    const box_gpu_atmos_luts_t *l = box_gpu_atmos_luts_ready(a, handle);
    bool result = l != NULL;
    if (result) {
        *texture = l->transmittance;
        *irradiance = l->irradiance;
        *builds = l->builds;
    }

    return result;
}

/** Get the sky view and aerial perspective of a view in a target, created on first use.
 *
 * @param gpu The backend
 * @param t The target
 * @param packet The packet
 * @param v The view
 * @return The state, marked as used by the packet
 */
static box_gpu_atmos_view_t* box_gpu_atmos_view(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    const box_render_packet_t *packet,
    const box_render_view_t *v)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    box_gpu_atmos_view_t *result = box_gpu_atmos_view_find(a, t, v);
    if (!result) {
        result = ecs_os_calloc_t(box_gpu_atmos_view_t);
        result->target = t->handle;
        result->view = v->view;
        result->uniforms = box_gpu_atmos_uniform_buffer(gpu);
        result->sky = box_gpu_atmos_texture(gpu, BOX_RENDER_ATMOS_SKY_WIDTH,
            BOX_RENDER_ATMOS_SKY_HEIGHT, 1, &result->sky_view);
        result->aerial = box_gpu_atmos_texture(gpu, BOX_RENDER_ATMOS_AERIAL_SIZE,
            BOX_RENDER_ATMOS_AERIAL_SIZE, BOX_RENDER_ATMOS_AERIAL_SIZE, &result->aerial_view);
        *ecs_vec_append_t(NULL, &a->views, box_gpu_atmos_view_t*) = result;
        gpu->pending.atmosphere_views ++;
    }

    result->frame = packet->frame;

    return result;
}

/** Record the cloud pass of a view whose sky draw reads its cloud layers at half resolution,
 * when its uniforms changed since the pass last ran.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param l The LUTs of its atmosphere
 * @param s The view
 */
static void box_gpu_atmos_view_clouds(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_gpu_atmos_luts_t *l,
    box_gpu_atmos_view_t *s)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    if (!s->cloud_stale || s->last.clouds[2] <= 0) {
        goto done;
    }

    WGPUBindGroupEntry cloud[6 + BOX_CLOUD_LAYER_MAX] = {
        { .binding = 0, .buffer = s->uniforms, .size = sizeof(box_gpu_atmos_uniforms_t) },
        { .binding = 1, .textureView = l->transmittance_view },
        { .binding = 2, .sampler = a->sampler },
        { .binding = 4, .textureView = s->sky_view },
        { .binding = 5, .textureView = s->cloud_view }
    };
    box_gpu_atmos_lit_bindings(gpu, s->lit, &cloud[5]);
    box_gpu_atmos_dispatch(gpu, encoder, BOX_RENDER_ATMOS_CLOUDS, s->groups, cloud,
        6 + BOX_CLOUD_LAYER_MAX, s->cloud_width, s->cloud_height, 1);
    s->cloud_stale = false;
done:
    return;
}

/** Check whether two uniforms of a view give the same sky view, aerial perspective and fog,
 * which do not read the cloud layers.
 *
 * @param a The first uniforms
 * @param b The second uniforms
 * @return Whether they are equal but for their cloud layers
 */
static bool box_gpu_atmos_sky_equal(
    const box_gpu_atmos_uniforms_t *a,
    const box_gpu_atmos_uniforms_t *b)
{
    box_gpu_atmos_uniforms_t x = *a, y = *b;
    ecs_os_memset_n(x.clouds, 0, float, 4);
    ecs_os_memset_n(y.clouds, 0, float, 4);
    ecs_os_memset_n(x.cloud_layers, 0, box_gpu_atmos_cloud_t, BOX_CLOUD_LAYER_MAX);
    ecs_os_memset_n(y.cloud_layers, 0, box_gpu_atmos_cloud_t, BOX_CLOUD_LAYER_MAX);

    return !ecs_os_memcmp(&x, &y, sizeof(x));
}

/** Check whether a view runs a HeightFog that takes its color from the atmosphere it renders.
 *
 * @param packet The packet
 * @param v The view
 * @return Whether one of its effect passes is such a fog
 */
static bool box_gpu_atmos_has_fog(
    const box_render_packet_t *packet,
    const box_render_view_t *v)
{
    bool result = false;
    int32_t i;
    if (!v->atmos.sky || v->effect_first + v->effect_count > ecs_vec_count(&packet->effects)) {
        goto done;
    }

    for (i = 0; i < v->effect_count && !result; i ++) {
        const box_render_effect_t *e = ecs_vec_get_t(
            &packet->effects, box_render_effect_t, v->effect_first + i);
        result = e->kind == BOX_RENDER_EFFECT_FOG && e->fog.atmosphere &&
            e->fog.atmosphere == v->atmos.entity;
    }

done:
    return result;
}

/** Write the cloud layers of a view into its uniforms: those whose texture the backend has, in
 * the order of the view, and remember their textures for the sky draw.
 *
 * @param gpu The backend
 * @param v The view
 * @param s The view state
 * @param u The uniforms
 */
static void box_gpu_atmos_clouds(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    box_gpu_atmos_view_t *s,
    box_gpu_atmos_uniforms_t *u)
{
    const box_render_view_atmos_t *in = &v->atmos;
    box_gpu_atmos_cloud_layers(gpu, in->clouds, in->sky ? in->cloud_count : 0,
        in->km_per_unit, u, s->clouds);
}

/** Record the pass that writes the fog in scatter color of a view from its sky view.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param packet The packet
 * @param l The LUTs of the scene of the view
 * @param s The view state, its sky view written
 */
static void box_gpu_atmos_fog(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_gpu_atmos_luts_t *l,
    box_gpu_atmos_view_t *s)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    if (!s->fog) {
        s->fog = box_gpu_atmos_texture(gpu, BOX_RENDER_ATMOS_FOG_WIDTH, 1, 1, &s->fog_view);
    }

    WGPUBindGroupEntry entries[5] = {
        { .binding = 0, .buffer = s->uniforms, .size = sizeof(box_gpu_atmos_uniforms_t) },
        { .binding = 1, .textureView = l->transmittance_view },
        { .binding = 2, .sampler = a->sampler },
        { .binding = 4, .textureView = s->sky_view },
        { .binding = 5, .textureView = s->fog_view }
    };
    box_gpu_atmos_dispatch(gpu, encoder, BOX_RENDER_ATMOS_FOG, s->groups, entries, 5,
        BOX_RENDER_ATMOS_FOG_WIDTH, 1, 1);
    s->fog_frame = packet->frame;
}

void box_gpu_atmosphere_view(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    box_gpu_atmos_luts_t *l = box_gpu_atmos_luts_ready(a, v->atmosphere);
    box_gpu_atmos_uniforms_t u;
    mat4 proj, view_proj;
    if (!l) {
        goto done;
    }

    box_gpu_atmos_view_t *s = box_gpu_atmos_view(gpu, t, packet, v);
    const box_render_view_atmos_t *in = &v->atmos;
    ecs_os_memset_t(&u, 0, box_gpu_atmos_uniforms_t);
    u.medium = l->medium;
    ecs_os_memcpy_n(u.sun, in->sun, float, 4);
    ecs_os_memcpy_n(u.sun_color, in->sun_color, float, 4);
    ecs_os_memcpy_n(u.night, in->night, float, 4);
    ecs_os_memcpy_n(u.sun_disk, in->sun_disk, float, 4);
    ecs_os_memcpy_n(u.moon, in->moon, float, 4);
    ecs_os_memcpy_n(u.moon_color, in->moon_color, float, 4);
    ecs_os_memcpy_n(u.moon_disk, in->moon_disk, float, 4);
    ecs_os_memcpy_n(u.fog_light, in->fog_light, float, 4);
    ecs_os_memcpy_n(u.fog_moon, in->fog_moon, float, 4);
    u.view[0] = in->altitude;
    u.view[1] = in->mie_anisotropy;
    u.view[2] = in->aerial_distance;
    u.view[3] = in->aerial_intensity;
    box_camera_projection(&v->camera_data,
        (float)t->desc.point_width, (float)t->desc.point_height, proj);
    glm_mat4_mul(proj, ECS_CONST_CAST(vec4*, v->view_matrix), view_proj);
    glm_mat4_inv(view_proj, u.inv_view_proj);
    box_gpu_atmos_clouds(gpu, v, s, &u);
    box_gpu_atmos_lits(gpu, encoder, &u, s->clouds, s->lit);
    uint32_t cw = (uint32_t)((t->desc.render_width + 1) / 2);
    uint32_t ch = (uint32_t)((t->desc.render_height + 1) / 2);
    bool cloud_resized = false;
    bool cloud_size = cw != s->cloud_width || ch != s->cloud_height;
    if (u.clouds[0] > 0 && cw && ch && cloud_size) {
        box_gpu_texture_release(&s->cloud, &s->cloud_view);
        box_gpu_group_release(&s->groups[BOX_RENDER_ATMOS_CLOUDS]);
        s->cloud = box_gpu_atmos_texture(gpu, cw, ch, 1, &s->cloud_view);
        s->cloud_width = cw;
        s->cloud_height = ch;
        cloud_resized = true;
    }

    if (u.clouds[0] > 0 && s->cloud) {
        u.clouds[2] = 1;
    }

    bool fog = box_gpu_atmos_has_fog(packet, v);
    bool same = s->luts == l && s->builds == l->builds && s->revision == a->pipelines.revision;
    bool sky_same = same && box_gpu_atmos_sky_equal(&u, &s->last);
    if (cloud_resized || !same || ecs_os_memcmp(&u, &s->last, sizeof(u))) {
        box_gpu_queue_write_buffer(gpu->queue, s->uniforms, 0, &u, sizeof(u));
        s->last = u;
        s->cloud_stale = true;
    }

    if (sky_same) {
        if (fog && s->fog_written) {
            s->fog_frame = packet->frame;
        } else if (fog) {
            box_gpu_atmos_fog(gpu, encoder, packet, l, s);
            s->fog_written = true;
        }

        box_gpu_atmos_view_clouds(gpu, encoder, l, s);
        goto done;
    }

    s->luts = l;
    s->builds = l->builds;
    s->revision = a->pipelines.revision;
    s->fog_written = fog;

    uint64_t size = sizeof(box_gpu_atmos_uniforms_t);
    WGPUBindGroupEntry sky[5] = {
        { .binding = 0, .buffer = s->uniforms, .size = size },
        { .binding = 1, .textureView = l->transmittance_view },
        { .binding = 2, .sampler = a->sampler },
        { .binding = 3, .textureView = l->multi_view },
        { .binding = 5, .textureView = s->sky_view }
    };
    WGPUBindGroupEntry aerial[6] = {
        { .binding = 0, .buffer = s->uniforms, .size = size },
        { .binding = 1, .textureView = l->transmittance_view },
        { .binding = 2, .sampler = a->sampler },
        { .binding = 3, .textureView = l->multi_view },
        { .binding = 4, .textureView = s->sky_view },
        { .binding = 6, .textureView = s->aerial_view }
    };
    box_gpu_atmos_dispatch(gpu, encoder, BOX_RENDER_ATMOS_SKY, s->groups, sky, 5,
        BOX_RENDER_ATMOS_SKY_WIDTH, BOX_RENDER_ATMOS_SKY_HEIGHT, 1);
    box_gpu_atmos_dispatch(gpu, encoder, BOX_RENDER_ATMOS_AERIAL, s->groups, aerial, 6,
        BOX_RENDER_ATMOS_AERIAL_SIZE, BOX_RENDER_ATMOS_AERIAL_SIZE,
        BOX_RENDER_ATMOS_AERIAL_SIZE);
    if (fog) {
        box_gpu_atmos_fog(gpu, encoder, packet, l, s);
    }

    box_gpu_atmos_view_clouds(gpu, encoder, l, s);
done:
    return;
}


bool box_gpu_atmosphere_sky(
    box_gpu_t *gpu,
    const box_render_view_t *v)
{
    return v->atmos.sky && box_gpu_atmos_luts_ready(gpu->atmosphere, v->atmosphere) != NULL;
}

WGPUTextureView box_gpu_atmosphere_fog(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    const box_render_packet_t *packet,
    const box_render_view_t *v)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    box_gpu_atmos_view_t *s = a && box_gpu_atmosphere_sky(gpu, v)
        ? box_gpu_atmos_view_find(a, t, v)
        : NULL;

    return s && s->fog && s->fog_frame == packet->frame ? s->fog_view : NULL;
}

void box_gpu_atmosphere_uniforms(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    box_gpu_view_uniforms_t *u)
{
    const box_render_view_atmos_t *in = &v->atmos;
    glm_vec4_zero(u->aerial);
    if ((v->features & BOX_RENDER_FEATURE_AERIAL) && box_gpu_atmosphere_sky(gpu, v)) {
        u->aerial[0] = in->km_per_unit;
        u->aerial[1] = in->aerial_distance > 0 ? 1.0f / in->aerial_distance : 0.0f;
        u->aerial[2] = (float)BOX_RENDER_ATMOS_AERIAL_SIZE;
        u->aerial[3] = 1.0f;
    }
}

void box_gpu_atmosphere_bindings(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    const box_render_view_t *v,
    WGPUBindGroupEntry *out)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    box_gpu_atmos_view_t *s = t && box_gpu_atmosphere_sky(gpu, v)
        ? box_gpu_atmos_view_find(a, t, v)
        : NULL;
    out[0] = (WGPUBindGroupEntry){
        .binding = 9,
        .textureView = s ? s->aerial_view : a->placeholder_view
    };
    out[1] = (WGPUBindGroupEntry){ .binding = 10, .sampler = a->sampler };
}

/** Get the sky pipeline of a color format, created on first use and again after the atmosphere
 * shader recompiled.
 *
 * @param gpu The backend
 * @param a The atmosphere state
 * @param format The format of the color target
 * @return The pipeline, NULL while the shader has no module
 */
static WGPURenderPipeline box_gpu_atmos_sky_pipeline(
    box_gpu_t *gpu,
    box_gpu_atmos_t *a,
    WGPUTextureFormat format)
{
    return box_gpu_pipeline_set_get(gpu, &a->sky_pipelines, 0, &(box_gpu_pass_desc_t){
        .shader = BOX_RENDER_SHADER_ATMOSPHERE,
        .layout = a->sky_pipeline_layout,
        .vertex = "sky_vs",
        .fragment = "sky_fs",
        .format = format,
        .depth = WGPUCompareFunction_Equal
    });
}

/** Record the fullscreen sky of a view with a uniform buffer.
 *
 * @param gpu The backend
 * @param pass The render pass
 * @param format The format of the color target
 * @param l The LUTs of the scene of the view
 * @param s The sky view of the view
 * @param uniforms The uniforms the sky reads
 * @param slot Slot of the bind group of the draw
 * @param clouds Cloud buffer of the draw, NULL for none
 * @return Whether the sky was drawn
 */
static bool box_gpu_atmos_sky_record(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    WGPUTextureFormat format,
    box_gpu_atmos_luts_t *l,
    box_gpu_atmos_view_t *s,
    WGPUBuffer uniforms,
    box_gpu_group_t *slot,
    WGPUTextureView clouds)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    WGPURenderPipeline pipeline = box_gpu_atmos_sky_pipeline(gpu, a, format);
    bool result = pipeline != NULL;
    if (!result) {
        goto done;
    }

    WGPUBindGroupEntry entries[6 + BOX_CLOUD_LAYER_MAX] = {
        { .binding = 0, .buffer = uniforms, .size = sizeof(box_gpu_atmos_uniforms_t) },
        { .binding = 1, .textureView = l->transmittance_view },
        { .binding = 2, .sampler = a->sampler },
        { .binding = 4, .textureView = s->sky_view }
    };
    box_gpu_atmos_lit_bindings(gpu, s->lit, &entries[4]);
    entries[5 + BOX_CLOUD_LAYER_MAX] = (WGPUBindGroupEntry){
        .binding = BOX_GPU_ATMOS_CLOUD_BUFFER,
        .textureView = clouds ? clouds : a->placeholder_2d };

    WGPUBindGroup group = box_gpu_group_get(gpu, slot, a->sky_layout, entries,
        6 + BOX_CLOUD_LAYER_MAX);
    box_gpu_pass_bind_pipeline(pass, pipeline);
    box_gpu_pass_bind_group(pass, 0, group, 0, NULL);
    box_gpu_pass_draw(pass, 3, 1, 0, 0);
done:
    return result;
}

bool box_gpu_atmosphere_draw_sky_mirrored(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    WGPURenderPassEncoder pass,
    WGPUTextureFormat format,
    const box_render_view_t *v,
    int32_t mirror,
    mat4 inv_view_proj)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    box_gpu_atmos_luts_t *l = v->atmos.sky ? box_gpu_atmos_luts_ready(a, v->atmosphere) : NULL;
    box_gpu_atmos_view_t *s = l ? box_gpu_atmos_view_find(a, t, v) : NULL;
    bool result = false;
    if (!s || mirror < 0 || mirror >= BOX_PLANAR_REFLECTION_MAX) {
        goto done;
    }

    bool buffered = s->mirror_cloud_views[mirror] &&
        s->mirror_cloud_frame[mirror] == s->frame;
    box_gpu_atmos_uniforms_t u = s->last;
    glm_mat4_copy(inv_view_proj, u.inv_view_proj);
    u.clouds[2] = buffered ? 1.0f : 0.0f;
    if (!s->mirrors[mirror]) {
        s->mirrors[mirror] = box_gpu_atmos_uniform_buffer(gpu);
    }

    box_gpu_queue_write_buffer(gpu->queue, s->mirrors[mirror], 0, &u, sizeof(u));
    result = box_gpu_atmos_sky_record(gpu, pass, format, l, s, s->mirrors[mirror],
        &s->mirror_groups[mirror], buffered ? s->mirror_cloud_views[mirror] : NULL);
done:
    return result;
}

void box_gpu_atmosphere_mirror_clouds(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_view_t *v,
    int32_t mirror,
    mat4 inv_view_proj,
    uint32_t width,
    uint32_t height)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    box_gpu_atmos_luts_t *l = v->atmos.sky ? box_gpu_atmos_luts_ready(a, v->atmosphere) : NULL;
    box_gpu_atmos_view_t *s = l ? box_gpu_atmos_view_find(a, t, v) : NULL;
    uint32_t w = (width + 1) / 2, h = (height + 1) / 2;
    if (!s || mirror < 0 || mirror >= BOX_PLANAR_REFLECTION_MAX || s->last.clouds[0] <= 0 ||
        !w || !h)
    {
        goto done;
    }

    if (s->mirror_cloud_size[mirror][0] != w || s->mirror_cloud_size[mirror][1] != h) {
        box_gpu_texture_release(&s->mirror_clouds[mirror], &s->mirror_cloud_views[mirror]);
        box_gpu_group_release(&s->mirror_cloud_groups[mirror]);
        s->mirror_clouds[mirror] = box_gpu_atmos_texture(gpu, w, h, 1,
            &s->mirror_cloud_views[mirror]);
        s->mirror_cloud_size[mirror][0] = w;
        s->mirror_cloud_size[mirror][1] = h;
    }

    box_gpu_atmos_uniforms_t u = s->last;
    glm_mat4_copy(inv_view_proj, u.inv_view_proj);
    u.clouds[2] = 1.0f;
    if (!s->mirrors[mirror]) {
        s->mirrors[mirror] = box_gpu_atmos_uniform_buffer(gpu);
    }

    box_gpu_queue_write_buffer(gpu->queue, s->mirrors[mirror], 0, &u, sizeof(u));
    WGPUBindGroupEntry cloud[6 + BOX_CLOUD_LAYER_MAX] = {
        { .binding = 0, .buffer = s->mirrors[mirror], .size = sizeof(u) },
        { .binding = 1, .textureView = l->transmittance_view },
        { .binding = 2, .sampler = a->sampler },
        { .binding = 4, .textureView = s->sky_view },
        { .binding = 5, .textureView = s->mirror_cloud_views[mirror] }
    };
    box_gpu_atmos_lit_bindings(gpu, s->lit, &cloud[5]);
    WGPUBindGroup group = box_gpu_group_get(gpu, &s->mirror_cloud_groups[mirror],
        a->layouts[BOX_RENDER_ATMOS_CLOUDS], cloud, 6 + BOX_CLOUD_LAYER_MAX);
    WGPUComputePassEncoder cp = box_gpu_atmos_begin(gpu, a, encoder, BOX_RENDER_ATMOS_CLOUDS);
    box_gpu_compute_bind_group(cp, 0, group, 0, NULL);
    box_gpu_compute_dispatch(cp, (w + BOX_GPU_ATMOS_GROUP - 1) / BOX_GPU_ATMOS_GROUP,
        (h + BOX_GPU_ATMOS_GROUP - 1) / BOX_GPU_ATMOS_GROUP, 1);
    box_gpu_compute_pass_end(cp);
    s->mirror_cloud_frame[mirror] = s->frame;
done:
    return;
}

bool box_gpu_atmosphere_draw_sky(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    WGPURenderPassEncoder pass,
    WGPUTextureFormat format,
    const box_render_view_t *v)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    box_gpu_atmos_luts_t *l = v->atmos.sky ? box_gpu_atmos_luts_ready(a, v->atmosphere) : NULL;
    box_gpu_atmos_view_t *s = l ? box_gpu_atmos_view_find(a, t, v) : NULL;

    return s && box_gpu_atmos_sky_record(gpu, pass, format, l, s, s->uniforms, &s->sky_group,
        s->cloud_view);
}

WGPUTexture box_gpu_atmosphere_lut(
    box_gpu_t *gpu,
    uint32_t handle,
    box_render_atmos_pass_t lut)
{
    const box_gpu_atmos_luts_t *l = gpu->atmosphere
        ? ecs_map_get_deref(&gpu->atmosphere->luts, box_gpu_atmos_luts_t, handle)
        : NULL;
    WGPUTexture result = NULL;
    if (l && l->revision) {
        result = lut == BOX_RENDER_ATMOS_TRANSMITTANCE ? l->transmittance : l->multi;
    }

    return result;
}

void box_gpu_atmosphere_sweep(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    box_gpu_atmos_t *a = gpu->atmosphere;
    int32_t i;
    for (i = a ? ecs_vec_count(&a->views) - 1 : -1; i >= 0; i --) {
        box_gpu_atmos_view_t *s = *ecs_vec_get_t(&a->views, box_gpu_atmos_view_t*, i);
        if (s->frame != packet->frame) {
            box_gpu_atmos_view_free(gpu, s);
            ecs_vec_remove_t(&a->views, box_gpu_atmos_view_t*, i);
        }
    }
}

#endif
