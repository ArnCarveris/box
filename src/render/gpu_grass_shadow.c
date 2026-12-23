/**
 * @file render/gpu_grass_shadow.c
 * @brief Shadows of the grass blades of the webgpu backend: the cull of the blades that cast
 * within the shadow distance of a Grass and their draws into the cascades and the light tiles.
 *
 * The compute pass of a view culls the blades of its cache that cast at coarser levels into
 * their own lists, which a render pass after the casters of each cascade they cast into draws
 * into its layer (grass.wgsl vs_shadow), again in every frame as the blades bend in its wind.
 *
 * The atlas of a scene whose Grass casts into the lights culls them from the cache of its first
 * view around its camera and draws them into each spot and point light tile.
 */

#include "gpu.h"
#include "packet_light.h"
#include "packet_terrain.h"
#include "wind.h"
#include "gpu_grass.h"
#include "gpu_shadow.h"
#include <math.h>

#ifdef BOX_RENDER_WGPU

uint32_t box_gpu_grass_shadow_capacity(
    const box_render_grass_t *g)
{
    float thin = box_render_grass_shadow_thin(g);
    double r0 = thin > 1.0f ? thin : 1.0;
    double r = g->shadow, rho = g->density, pi = 3.14159265358979, blades;
    uint32_t result = 0;
    if (!(r > 0.0)) {
        goto done;
    }

    blades = r <= r0 ? pi * r * r * rho
        : pi * rho * r0 * r0 * (1.0 + 2.0 * log(r / r0));
    blades = blades * 1.25 + 1024.0;
    result = blades > (double)BOX_GPU_GRASS_CAPACITY_MAX
        ? BOX_GPU_GRASS_CAPACITY_MAX : (uint32_t)blades;
    result = result < BOX_GPU_GRASS_CAPACITY_MIN ? BOX_GPU_GRASS_CAPACITY_MIN : result;
    result = (result + BOX_GPU_GRASS_GROUP - 1u) / BOX_GPU_GRASS_GROUP * BOX_GPU_GRASS_GROUP;
done:
    return result;
}

/** Get a shadow pipeline: the blades that cast as triangle strips, both sides, depth only into a
 * shadow map with reversed Z, as the shadow pipelines of the casters write it.
 *
 * @param gpu The backend
 * @param point Whether it draws into an octant of a point light tile, discarding outside it
 * @return The pipeline, NULL without a draw shader or while it is created
 */
static WGPURenderPipeline box_gpu_grass_shadow_pipeline(
    box_gpu_t *gpu,
    bool point)
{
    return box_gpu_pipeline_set_get(gpu, &gpu->grass->shadows, point, &(box_gpu_pass_desc_t){
        .shader = BOX_RENDER_SHADER_GRASS,
        .layout = gpu->grass->shadow_pipeline_layout,
        .vertex = point ? "vs_shadow_point" : "vs_shadow",
        .fragment = point ? "fs_shadow_point" : NULL,
        .depth = WGPUCompareFunction_Greater,
        .depth_format = BOX_GPU_SHADOW_FORMAT,
        .depth_write = true,
        .cull = WGPUCullMode_None,
        .topology = WGPUPrimitiveTopology_TriangleStrip
    });
}

/** Make a frame of a Grass cull the blades that cast shadows: out to its shadow distance, at the
 * coarser levels of the shadows, thinning and shrinking away from where the shadows start to
 * fade.
 *
 * @param e The Grass
 * @param direction Direction toward the light whose shadows sweep the frustum
 * @param reach How far along the light the shadows sweep it, 0 for none
 * @param out The frame of box_gpu_grass_frame out to the shadow distance
 */
static void box_gpu_grass_cast_frame(
    const box_gpu_grass_entity_t *e,
    const float direction[3],
    float reach,
    box_gpu_grass_frame_t *out)
{
    const box_render_grass_t *g = &e->grass;
    float fade = box_render_grass_shadow_fade(g);
    out->lod[0] = 0.0f;
    out->lod[1] = g->shadow * BOX_RENDER_GRASS_SHADOW_LOD;
    out->lod[2] = box_render_grass_shadow_thin(g);
    out->lod[3] = fade < g->lod[2] * 0.85f ? fade : g->lod[2] * 0.85f;
    out->light[0] = direction[0];
    out->light[1] = direction[1];
    out->light[2] = direction[2];
    out->light[3] = 0.0f;
    out->caster[0] = g->shadow;
    out->caster[1] = fade;
    out->caster[2] = reach;
    out->caster[3] = 1.0f;
}

/** Begin a render pass that draws the blades that cast shadows into a shadow map, which it
 * loads, whose GPU time the profile adds to the grass time.
 *
 * @param gpu The backend
 * @param s The grass passes
 * @param encoder The encoder
 * @param target The layer of the cascade or the atlas
 * @return The pass, with the empty group at 0
 */
static WGPURenderPassEncoder box_gpu_grass_shadow_pass(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    WGPUCommandEncoder encoder,
    WGPUTextureView target)
{
    WGPURenderPassDepthStencilAttachment depth = {
        .view = target,
        .depthLoadOp = WGPULoadOp_Load,
        .depthStoreOp = WGPUStoreOp_Store
    };
    WGPURenderPassDescriptor desc = {
        .depthStencilAttachment = &depth
    };
    box_gpu_profile_sum(gpu, &gpu->pending.grass_ns, &gpu->pending.grass_timed);
    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder, &desc,
        "grass shadow");
    box_gpu_pass_bind_group(pass, 0, s->empty_group, 0, NULL);

    return pass;
}

/** Record the indirect draws of the levels of the blades of a Grass that cast shadows, with a
 * frame of the cascade or the tile in the ring.
 *
 * @param gpu The backend
 * @param s The grass passes
 * @param pass The shadow pass of the grass
 * @param c The cache of the Grass
 * @param mode The lists of the blades that cast, box_gpu_grass_mode_t
 * @param frame Their frame with the projection and the light of the cascade or the tile
 * @return Whether its blades were drawn, false when the ring is full
 */
static bool box_gpu_grass_cast(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    WGPURenderPassEncoder pass,
    const box_gpu_grass_cache_t *c,
    int32_t mode,
    const box_gpu_grass_frame_t *frame)
{
    bool result = false;
    uint32_t offset;
    if (!c->draw_group.group || !box_gpu_grass_frame_write(gpu, s, frame, &offset)) {
        goto done;
    }

    gpu->pending.shadow_draws += box_gpu_grass_draws(pass, c, mode, offset);
    result = true;
done:
    return result;
}

void box_gpu_grass_cull_shadows(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    WGPUComputePassEncoder pass,
    const box_render_packet_t *packet,
    box_gpu_grass_entity_t *e,
    box_gpu_grass_cache_t *c,
    const box_render_view_t *v,
    const box_gpu_lens_t *lens,
    const box_gpu_view_uniforms_t *u)
{
    box_gpu_grass_frame_t frame;
    uint32_t offset = 0;
    if (!c->caps[BOX_GPU_GRASS_CASTERS] || !box_render_grass_cascades(&e->grass, &v->shadows)) {
        goto done;
    }

    const float *light = v->shadows.direction;
    float reach = box_render_grass_shadow_reach(&e->grass, light);
    box_gpu_grass_frame(packet, e, c, e->grass.shadow, BOX_GPU_GRASS_CASTERS, &frame);
    ecs_os_memcpy_n(frame.view_proj, lens->view_proj, float, 16);
    box_gpu_grass_pixel(v, lens, u, frame.pixel);
    box_gpu_grass_cast_frame(e, light, reach, &frame);
    if (box_gpu_grass_cull(gpu, s, pass, c, &frame, &offset)) {
        c->shadow_recorded = s->recording;
        c->shadow_frame = frame;
    }

done:
    return;
}

uint32_t box_gpu_grass_cascades(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_view_t *v)
{
    box_gpu_grass_t *s = gpu->grass;
    uint32_t result = 0, casters = 0;
    if (!s || s->view != v) {
        goto done;
    }

    ecs_map_iter_t it = ecs_map_iter(&s->entities);
    while (ecs_map_next(&it)) {
        box_gpu_grass_entity_t *e = ecs_map_ptr(&it);
        if (e->frame != packet->frame || e->grass.scene != v->scene) {
            continue;
        }

        uint32_t mask = box_render_grass_cascades(&e->grass, &v->shadows);
        casters |= mask;
        const box_gpu_grass_cache_t *c = box_gpu_grass_cache_find(e, v->key);
        if (c && c->shadow_recorded && c->shadow_recorded == s->recording) {
            result |= mask;
        }
    }

    if (casters) {
        box_gpu_grass_shadow_pipeline(gpu, false);
    }

done:
    return result;
}

bool box_gpu_grass_shadow(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_view_t *v,
    int32_t cascade,
    const float *matrix)
{
    box_gpu_grass_t *s = gpu->grass;
    WGPURenderPipeline pipeline = NULL;
    box_gpu_grass_frame_t frame;
    if (!s || !s->active || s->view != v) {
        goto done;
    }

    ecs_map_iter_t it = ecs_map_iter(&s->entities);
    while (ecs_map_next(&it)) {
        box_gpu_grass_entity_t *e = ecs_map_ptr(&it);
        const box_gpu_grass_cache_t *c = box_gpu_grass_cache_find(e, v->key);
        if (!c || c->shadow_recorded != s->recording || !c->shadow_recorded ||
            !(box_render_grass_cascades(&e->grass, &v->shadows) & (1u << cascade)))
        {
            continue;
        }

        if (!pipeline) {
            pipeline = box_gpu_grass_shadow_pipeline(gpu, false);
            if (!pipeline) {
                goto done;
            }

            box_gpu_pass_bind_group(pass, 0, s->empty_group, 0, NULL);
            box_gpu_pass_bind_pipeline(pass, pipeline);
            gpu->pending.grass_cascades ++;
        }

        frame = c->shadow_frame;
        ecs_os_memcpy_n(frame.view_proj, matrix, float, 16);
        box_gpu_grass_cast(gpu, s, pass, c, BOX_GPU_GRASS_CASTERS, &frame);
    }

done:
    return pipeline != NULL;
}

/** Find the view the blades of the scene of an atlas cast into its light tiles around: the
 * first lit view of the scene with a depth, whose caches they are culled from.
 *
 * @param packet The packet
 * @param scene The scene of the atlas
 * @param out Receives the local position of its camera
 * @return The view, NULL when the scene has none
 */
static const box_render_view_t* box_gpu_grass_atlas_view(
    const box_render_packet_t *packet,
    ecs_entity_t scene,
    float out[3])
{
    const box_render_view_t *result = NULL;
    int32_t i, count = ecs_vec_count(&packet->views);
    for (i = 0; i < count && !result; i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&packet->views, box_render_view_t, i);
        if (v->scene == scene && v->lights.enabled && !v->impostor &&
            box_camera_has_depth(&v->camera_data))
        {
            out[0] = box_render_view_cull_transform(v)[3][0];
            out[1] = box_render_view_cull_transform(v)[3][1];
            out[2] = box_render_view_cull_transform(v)[3][2];
            result = v;
        }
    }

    return result;
}

bool box_gpu_grass_lights(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    ecs_entity_t scene)
{
    bool result = false;
    float camera[3];
    int32_t i, count = ecs_vec_count(&packet->grasses);
    if (!gpu->grass || !box_gpu_grass_atlas_view(packet, scene, camera)) {
        goto done;
    }

    for (i = 0; i < count && !result; i ++) {
        const box_render_grass_t *g = ecs_vec_get_t(&packet->grasses, box_render_grass_t, i);
        result = g->scene == scene && g->shadow_lights && g->shadow > 0.0f;
    }

done:
    return result;
}

/** Cull the blades of the Grass entities of the scene of an atlas that cast into its light
 * tiles from their caches for the first view of the scene, updated around its camera, all of
 * them within their shadow distance.
 *
 * @param gpu The backend
 * @param s The grass passes
 * @param encoder The encoder
 * @param packet The packet
 * @param scene The scene of the atlas
 * @return Whether blades were culled
 */
static bool box_gpu_grass_atlas_cull(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    ecs_entity_t scene)
{
    static const float up[3] = { 0.0f, 1.0f, 0.0f };
    WGPUComputePassEncoder pass = NULL;
    box_gpu_grass_frame_t frame;
    float camera[3];
    bool result = false;
    uint32_t offset;
    const box_render_view_t *v = box_gpu_grass_atlas_view(packet, scene, camera);
    if (!v || !box_gpu_grass_pipelines(gpu)) {
        goto done;
    }

    s->recording ++;
    s->view = NULL;
    ecs_map_iter_t it = ecs_map_iter(&s->entities);
    while (ecs_map_next(&it)) {
        box_gpu_grass_entity_t *e = ecs_map_ptr(&it);
        if (e->frame != packet->frame || e->grass.scene != scene || !e->grass.shadow_lights ||
            !(e->grass.shadow > 0.0f))
        {
            continue;
        }

        box_gpu_grass_cache_t *c = box_gpu_grass_cache(gpu, s, e, v->key);
        if (!pass) {
            pass = box_gpu_grass_pass(gpu, encoder);
        }

        box_gpu_grass_update(gpu, s, pass, packet, e, c, camera);
        box_gpu_grass_frame(packet, e, c, e->grass.shadow, BOX_GPU_GRASS_LIGHTS, &frame);
        box_gpu_grass_cast_frame(e, up, 0.0f, &frame);
        if (box_gpu_grass_cull(gpu, s, pass, c, &frame, &offset)) {
            c->lights_recorded = s->recording;
            c->lights_frame = frame;
            result = true;
        }
    }

    if (pass) {
        box_gpu_compute_pass_end(pass);
    }

done:
    return result;
}

/** Record the draws of the blades that cast into a light tile, into each octant of a point
 * light tile.
 *
 * @param gpu The backend
 * @param s The grass passes
 * @param pass The shadow pass of the grass over the atlas, its viewport on the tile
 * @param scene The scene of the atlas
 * @param tile The tile
 * @param spot Pipeline of the spot light tiles
 * @param point Pipeline of the point light tiles, NULL while it is created
 * @return Whether blades were drawn
 */
static bool box_gpu_grass_tile(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    WGPURenderPassEncoder pass,
    ecs_entity_t scene,
    const box_render_shadow_tile_t *tile,
    WGPURenderPipeline spot,
    WGPURenderPipeline point)
{
    bool octahedral = tile->projection == BOX_RENDER_SHADOW_OCTAHEDRAL, result = false;
    box_gpu_grass_frame_t frame;
    int32_t o, i;
    if (octahedral && !point) {
        goto done;
    }

    box_gpu_pass_bind_pipeline(pass, octahedral ? point : spot);
    ecs_map_iter_t it = ecs_map_iter(&s->entities);
    while (ecs_map_next(&it)) {
        box_gpu_grass_entity_t *e = ecs_map_ptr(&it);
        if (e->grass.scene != scene || !e->grass.shadow_lights) {
            continue;
        }

        for (i = 0; i < ecs_vec_count(&e->caches); i ++) {
            const box_gpu_grass_cache_t *c = *ecs_vec_get_t(&e->caches,
                box_gpu_grass_cache_t*, i);
            if (c->lights_recorded != s->recording || !c->lights_recorded) {
                continue;
            }

            frame = c->lights_frame;
            ecs_os_memcpy_n(frame.light, tile->position, float, 3);
            for (o = 0; o < (octahedral ? BOX_RENDER_SHADOW_OCTANTS : 1); o ++) {
                if (octahedral) {
                    ecs_os_memset_n(frame.view_proj, 0, float, 16);
                    frame.light[3] = 2.0f + (float)o;
                    frame.planes[0] = tile->near_;
                    frame.planes[1] = tile->far_;
                } else {
                    ecs_os_memcpy_n(frame.view_proj, tile->matrix, float, 16);
                    frame.light[3] = 1.0f;
                }

                result = box_gpu_grass_cast(gpu, s, pass, c, BOX_GPU_GRASS_LIGHTS, &frame) ||
                    result;
            }
        }
    }

done:
    return result;
}

void box_gpu_grass_atlas(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_shadow_atlas_t *a,
    const bool *renders,
    WGPUTextureView target,
    int32_t resolution)
{
    box_gpu_grass_t *s = gpu->grass;
    WGPURenderPassEncoder pass = NULL;
    int32_t i;
    if (!s || !s->active || !box_gpu_grass_lights(gpu, packet, a->scene)) {
        goto done;
    }

    WGPURenderPipeline spot = box_gpu_grass_shadow_pipeline(gpu, false);
    WGPURenderPipeline point = box_gpu_grass_shadow_pipeline(gpu, true);
    if (!spot || !box_gpu_grass_atlas_cull(gpu, s, encoder, packet, a->scene)) {
        goto done;
    }

    for (i = 0; i < a->count; i ++) {
        const box_render_shadow_tile_t *tile = ecs_vec_get_t(
            &packet->shadow_tiles, box_render_shadow_tile_t, a->first + i);
        if (!renders[i] || tile->size < 1 || tile->x < 0 || tile->y < 0 ||
            tile->x + tile->size > resolution || tile->y + tile->size > resolution)
        {
            continue;
        }

        if (!pass) {
            pass = box_gpu_grass_shadow_pass(gpu, s, encoder, target);
        }

        wgpuRenderPassEncoderSetViewport(pass, (float)tile->x, (float)tile->y,
            (float)tile->size, (float)tile->size, 0.0f, 1.0f);
        wgpuRenderPassEncoderSetScissorRect(pass, (uint32_t)tile->x, (uint32_t)tile->y,
            (uint32_t)tile->size, (uint32_t)tile->size);
        if (tile->side) {
            box_gpu_atlas_side(pass, tile);
        }

        if (box_gpu_grass_tile(gpu, s, pass, a->scene, tile, spot, point)) {
            gpu->pending.grass_tiles ++;
        }
    }

    if (pass) {
        wgpuRenderPassEncoderEnd(pass);
        wgpuRenderPassEncoderRelease(pass);
    }

done:
    return;
}

#endif
