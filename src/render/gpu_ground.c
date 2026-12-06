/**
 * @file render/gpu_ground.c
 * @brief The ground maps of the scenes: the heights of the TerrainSampled terrain of a scene
 * around the render origin, sampled by a compute pass into a texture the forward pass reads,
 * for the TextureLayer entities whose altitude is above the ground.
 */

#include "gpu.h"
#include "gpu_terrain.h"
#include "gpu_texture.h"

/** Texels along an edge of a ground map */
#define BOX_GPU_GROUND_SIZE (512)

/** Meters between the texels of a ground map */
#define BOX_GPU_GROUND_SPACING (0.5)

/** Texels along an edge of a workgroup of the ground map shader */
#define BOX_GPU_GROUND_GROUP (8)

/** Uniforms of the ground map shader (GroundParams of ground_map.wgsl), 32 bytes */
typedef struct box_gpu_ground_params_t {
    int32_t whole[4];               /**< Absolute x and z of the first texel, whole meters,
                                     *   then texels along an edge, unused */
    float rest[4];                  /**< The rest of x and z, meters between texels, local
                                     *   height of world height 0 */
} box_gpu_ground_params_t;

/** The ground map of a scene */
typedef struct box_gpu_ground_map_t {
    WGPUTexture texture;            /**< R32Float local heights */
    WGPUTextureView view;           /**< View of texture */
    WGPUBuffer params;              /**< Uniform buffer of the params */
    box_gpu_group_t group;          /**< Binds params and texture to the shader */
    float window[4];                /**< The ground of the View uniform */
    float plane;                    /**< Local height of world height 0 */
    int64_t frame;                  /**< Frame of the last packet that sampled it */
} box_gpu_ground_map_t;

/** Backend state of the ground maps */
struct box_gpu_ground_t {
    WGPUBindGroupLayout layout;     /**< Params and the output of the shader */
    WGPUPipelineLayout pipeline_layout; /**< Sampled terrain, then layout */
    box_gpu_compute_set_t pipelines; /**< The shader */
    WGPUTextureView none;           /**< 1x1 map of a view without a ground map */
    ecs_map_t maps;                 /**< Scene entity to its box_gpu_ground_map_t */
    int32_t layers;                 /**< Layer entities whose altitude is above the ground */
};

void box_gpu_ground_init(
    box_gpu_t *gpu)
{
    box_gpu_ground_t *g = ecs_os_calloc_t(box_gpu_ground_t);
    WGPUBindGroupLayoutEntry entries[2] = {
        box_gpu_entry_uniform(0, WGPUShaderStage_Compute, sizeof(box_gpu_ground_params_t)),
        box_gpu_entry_storage_texture(1, WGPUShaderStage_Compute,
            WGPUStorageTextureAccess_WriteOnly, WGPUTextureFormat_R32Float,
            WGPUTextureViewDimension_2D)
    };
    g->layout = wgpuDeviceCreateBindGroupLayout(gpu->device, &(WGPUBindGroupLayoutDescriptor){
        .entryCount = 2,
        .entries = entries
    });
    g->none = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = WGPUTextureFormat_R32Float
    });
    ecs_map_init(&g->maps, NULL);
    gpu->ground = g;
}

/** Free a ground map.
 *
 * @param ptr The map
 */
static void box_gpu_ground_map_free(
    void *ptr)
{
    box_gpu_ground_map_t *m = ptr;
    box_gpu_group_release(&m->group);
    box_gpu_texture_release(&m->texture, &m->view);
    BOX_GPU_RELEASE(m->params, wgpuBufferRelease);
    ecs_os_free(m);
}

void box_gpu_ground_fini(
    box_gpu_t *gpu)
{
    box_gpu_ground_t *g = gpu->ground;
    if (!g) {
        goto done;
    }

    box_gpu_map_sweep(&g->maps, -1, offsetof(box_gpu_ground_map_t, frame),
        box_gpu_ground_map_free);
    ecs_map_fini(&g->maps);
    box_gpu_compute_set_release(&g->pipelines);
    BOX_GPU_RELEASE(g->pipeline_layout, wgpuPipelineLayoutRelease);
    wgpuBindGroupLayoutRelease(g->layout);
    ecs_os_free(g);
    gpu->ground = NULL;
done:
    return;
}

void box_gpu_ground_layers(
    box_gpu_t *gpu,
    const box_render_texture_layer_t *was,
    const box_render_texture_layer_t *values)
{
    if (gpu->ground) {
        gpu->ground->layers += ((values && values->flags[0] & BOX_RENDER_LAYER_GROUND) ? 1 : 0) -
            ((was && was->flags[0] & BOX_RENDER_LAYER_GROUND) ? 1 : 0);
    }
}

/** Get the pipeline of the ground map shader, after the layout of the sampled terrains exists.
 *
 * @param gpu The backend
 * @return The pipeline, NULL while the shader has no module or it is created
 */
static WGPUComputePipeline box_gpu_ground_pipeline(
    box_gpu_t *gpu)
{
    box_gpu_ground_t *g = gpu->ground;
    WGPUComputePipeline result = NULL;
    if (!g->pipeline_layout) {
        WGPUBindGroupLayout layouts[2] = { gpu->terrain->sample_layout, g->layout };
        g->pipeline_layout = wgpuDeviceCreatePipelineLayout(gpu->device,
            &(WGPUPipelineLayoutDescriptor){
                .bindGroupLayoutCount = 2,
                .bindGroupLayouts = layouts
            });
    }

    box_gpu_compute_entry_t entry = { g->pipeline_layout, "main" };
    if (box_gpu_compute_set_update(gpu, &g->pipelines, BOX_RENDER_SHADER_GROUND_MAP, &entry, 1)) {
        result = box_gpu_compute_set_pipeline(&g->pipelines, 0);
    }

    return result;
}

/** Get the ground map of a scene, created on first use, and place it around the render origin.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param scene The scene
 * @param params Receives the params of the shader
 * @return The map
 */
static box_gpu_ground_map_t* box_gpu_ground_map(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    ecs_entity_t scene,
    box_gpu_ground_params_t *params)
{
    box_gpu_ground_t *g = gpu->ground;
    box_gpu_ground_map_t *m = ecs_map_get_deref(&g->maps, box_gpu_ground_map_t, scene);
    double half = 0.5 * BOX_GPU_GROUND_SPACING * (BOX_GPU_GROUND_SIZE - 1);
    double x = floor((packet->origin[0] - half) / BOX_GPU_GROUND_SPACING) *
        BOX_GPU_GROUND_SPACING;
    double z = floor((packet->origin[2] - half) / BOX_GPU_GROUND_SPACING) *
        BOX_GPU_GROUND_SPACING;
    if (!m) {
        m = ecs_os_calloc_t(box_gpu_ground_map_t);
        m->texture = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
            .usage = WGPUTextureUsage_StorageBinding | WGPUTextureUsage_TextureBinding,
            .dimension = WGPUTextureDimension_2D,
            .size = { BOX_GPU_GROUND_SIZE, BOX_GPU_GROUND_SIZE, 1 },
            .format = WGPUTextureFormat_R32Float,
            .mipLevelCount = 1,
            .sampleCount = 1
        });
        m->view = wgpuTextureCreateView(m->texture, NULL);
        m->params = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
            .size = sizeof(box_gpu_ground_params_t)
        });
        ecs_map_insert_ptr(&g->maps, scene, m);
    }

    m->frame = packet->frame;
    m->plane = (float)-packet->origin[1];
    m->window[0] = (float)(x - packet->origin[0]);
    m->window[1] = (float)(z - packet->origin[2]);
    m->window[2] = (float)BOX_GPU_GROUND_SPACING;
    m->window[3] = (float)BOX_GPU_GROUND_SIZE;
    *params = (box_gpu_ground_params_t){
        .whole = { (int32_t)floor(x), (int32_t)floor(z), BOX_GPU_GROUND_SIZE, 0 },
        .rest = { (float)(x - floor(x)), (float)(z - floor(z)),
            (float)BOX_GPU_GROUND_SPACING, m->plane }
    };

    return m;
}

void box_gpu_ground_render(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    box_gpu_ground_t *g = gpu->ground;
    WGPUComputePassEncoder pass = NULL;
    int32_t i, count = ecs_vec_count(&packet->terrain_samples);
    WGPUComputePipeline pipeline = g && g->layers > 0 && count
        ? box_gpu_ground_pipeline(gpu) : NULL;
    uint32_t groups = (BOX_GPU_GROUND_SIZE + BOX_GPU_GROUND_GROUP - 1) / BOX_GPU_GROUND_GROUP;
    for (i = 0; pipeline && i < count; i ++) {
        const box_render_terrain_sample_t *s = ecs_vec_get_t(&packet->terrain_samples,
            box_render_terrain_sample_t, i);
        box_gpu_ground_map_t *m = ecs_map_get_deref(&g->maps, box_gpu_ground_map_t, s->scene);
        WGPUBindGroup terrain = box_gpu_terrain_sample_group(gpu, s->terrain);
        box_gpu_ground_params_t params;
        if (!terrain || (m && m->frame == packet->frame)) {
            continue;
        }

        m = box_gpu_ground_map(gpu, packet, s->scene, &params);
        box_gpu_queue_write_buffer(gpu->queue, m->params, 0, &params, sizeof(params));
        WGPUBindGroupEntry entries[2] = {
            { .binding = 0, .buffer = m->params, .size = sizeof(box_gpu_ground_params_t) },
            { .binding = 1, .textureView = m->view }
        };
        WGPUBindGroup group = box_gpu_group_get(gpu, &m->group, g->layout, entries, 2);
        if (!pass) {
            pass = box_gpu_compute_pass(gpu, box_gpu_frame_encoder(gpu), NULL, "ground");
            box_gpu_compute_bind_pipeline(pass, pipeline);
        }

        box_gpu_compute_bind_group(pass, 0, terrain, 0, NULL);
        box_gpu_compute_bind_group(pass, 1, group, 0, NULL);
        box_gpu_compute_dispatch(pass, groups, groups, 1);
    }

    if (pass) {
        box_gpu_compute_pass_end(pass);
    }

    if (g) {
        box_gpu_map_sweep(&g->maps, packet->frame, offsetof(box_gpu_ground_map_t, frame),
            box_gpu_ground_map_free);
    }
}

/** Get the ground map of a scene sampled by the last packet.
 *
 * @param gpu The backend
 * @param scene The scene
 * @return The map, NULL for none
 */
static const box_gpu_ground_map_t* box_gpu_ground_of(
    const box_gpu_t *gpu,
    ecs_entity_t scene)
{
    const box_gpu_ground_t *g = gpu->ground;

    return g && g->layers > 0
        ? ecs_map_get_deref(&g->maps, box_gpu_ground_map_t, scene) : NULL;
}

void box_gpu_ground_uniforms(
    const box_gpu_t *gpu,
    ecs_entity_t scene,
    const double *origin,
    box_gpu_view_uniforms_t *u)
{
    const box_gpu_ground_map_t *m = box_gpu_ground_of(gpu, scene);
    glm_vec4_zero(u->ground);
    glm_vec4_zero(u->ground_plane);
    u->ground_plane[0] = (float)-origin[1];
    if (m) {
        glm_vec4_copy(ECS_CONST_CAST(float*, m->window), u->ground);
    }
}

WGPUTextureView box_gpu_ground_view(
    const box_gpu_t *gpu,
    ecs_entity_t scene)
{
    const box_gpu_ground_map_t *m = box_gpu_ground_of(gpu, scene);

    return m ? m->view : gpu->ground->none;
}
