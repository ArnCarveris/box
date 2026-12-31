/**
 * @file render/gpu_cull_frustums.c
 * @brief The frustums the cull tests for a target: those of a view and the cascades of its
 * shadows, of its planar reflections, of the tiles of the shadow atlas and of probe captures,
 * added as cull groups (box_gpu_cull_groups_add).
 */

#include "gpu.h"
#include "gpu_batch.h"
#include "packet_light.h"
#include "gpu_cull.h"
#include "gpu_forward.h"
#include "packet_material.h"
#include "gpu_shadow.h"
#include "shadows.h"
#include "../portal/portal.h"

#ifdef BOX_RENDER_WGPU

/** Get a frustum that keeps everything: planes without a direction and no smallest size.
 *
 * @param out Receives the frustum
 */
static void box_gpu_cull_frustum_all(
    box_gpu_cull_frustum_t *out)
{
    int32_t i;
    ecs_os_memset_t(out, 0, box_gpu_cull_frustum_t);
    for (i = 0; i < 6; i ++) {
        out->planes[i][3] = 1.0f;
    }
}

/** Clear the uniforms of the cull groups of a cull view and set the render origin.
 *
 * @param gpu The backend
 * @param base Receives the uniforms
 */
static void box_gpu_cull_base_init(
    const box_gpu_t *gpu,
    box_gpu_cull_uniforms_t *base)
{
    ecs_os_memset_t(base, 0, box_gpu_cull_uniforms_t);
    box_gpu_origin_split(gpu->origin, base->origin);
}

/** Start the description of a frustum that keeps everything.
 *
 * @param desc Receives the description
 * @param view Entity of the view, 0 for none
 * @param slot Slot of the view in the view buffer
 * @param cascade Cascade of the frustum, -1 for the view itself
 * @param index Index of the view in the packet, -1 for none
 * @param flags BOX_GPU_CULL_ flags
 */
static void box_gpu_cull_desc_init(
    box_gpu_cull_desc_t *desc,
    ecs_entity_t view,
    int32_t slot,
    int32_t cascade,
    int32_t index,
    uint32_t flags)
{
    ecs_os_memset_t(desc, 0, box_gpu_cull_desc_t);
    desc->view = view;
    desc->slot = slot;
    desc->cascade = cascade;
    desc->index = index;
    desc->flags = flags;
    box_gpu_cull_frustum_all(&desc->frustum);
}

/** Give the frustum of a description the planes and the smallest projected size of a
 * projection; a minimum size above 0 sets BOX_GPU_CULL_SIZE.
 *
 * @param desc The description
 * @param view_proj World to clip space of the frustum
 * @param pixels Pixels per unit at w 1
 * @param min_size Smallest projected size in pixels that is drawn, 0 for none
 * @param perspective Whether the projection divides by w
 */
static void box_gpu_cull_desc_project(
    box_gpu_cull_desc_t *desc,
    mat4 view_proj,
    float pixels,
    float min_size,
    bool perspective)
{
    int32_t i;
    box_gpu_cull_planes(view_proj, desc->frustum.planes);
    for (i = 0; i < 4; i ++) {
        desc->frustum.clip_w[i] = view_proj[i][3];
    }

    desc->frustum.size[0] = pixels;
    desc->frustum.size[1] = min_size > 0 ? min_size : 0.0f;
    desc->frustum.size[2] = perspective ? 1.0f : 0.0f;
    desc->flags |= min_size > 0 ? BOX_GPU_CULL_SIZE : 0;
}

/** Give the groups of a view the levels of detail of the view (LodSettings), picked by the
 * distance from a camera, until box_gpu_cull_lod_end. The camera is also the one the draw
 * ranges of the instances are measured from, with or without levels.
 *
 * @param c The cull state
 * @param v The view
 * @param camera World position of the camera that picks the levels
 * @param base Uniforms of the groups, which receive the camera and the distances
 */
static void box_gpu_cull_lod_begin(
    box_gpu_cull_t *c,
    const box_render_view_t *v,
    const float *camera,
    box_gpu_cull_uniforms_t *base)
{
    int32_t i;
    glm_vec3_copy(ECS_CONST_CAST(float*, camera), base->camera);
    base->camera[3] = 1.0f;
    const Camera *lens = box_render_view_cull_camera(v);
    if (lens->ortho) {
        base->projection[0] = lens->ortho_height;
    } else {
        base->projection[1] = 0.5f / glm_max(0.001f, tanf(glm_rad(lens->fov) * 0.5f));
    }

    c->lod_levels = v->lod.levels > 1 ? v->lod.levels : 0;
    if (!c->lod_levels) {
        goto done;
    }

    for (i = 1; i < BOX_LOD_LEVELS_MAX; i ++) {
        base->lod[i] = v->lod.distances[i];
    }

    base->lod[0] = v->lod.fade;

done:
    return;
}

/** Stop giving the groups that are added levels of detail.
 *
 * @param c The cull state
 */
static void box_gpu_cull_lod_end(
    box_gpu_cull_t *c)
{
    c->lod_levels = 0;
}

/** Give a caster frustum the flags of the sectors its sun or its light lights, NULL when the
 * packet does not hold them.
 *
 * @param desc The frustum
 * @param packet The packet
 * @param first First flag in the packet
 * @param count Flags, 0 for none
 */
static void box_gpu_cull_desc_sunlit(
    box_gpu_cull_desc_t *desc,
    const box_render_packet_t *packet,
    int32_t first,
    int32_t count)
{
    if (count > 0 && first + count <= ecs_vec_count(&packet->sunlit)) {
        desc->sunlit = ecs_vec_get_t(&packet->sunlit, bool, first);
        desc->sunlit_count = count;
    }
}

void box_gpu_cull_desc_place(
    box_gpu_cull_desc_t *desc,
    const box_render_packet_t *packet,
    const box_render_place_t *place)
{
    box_gpu_cull_desc_sunlit(desc, packet, place->first, place->count);
    desc->apart = desc->sunlit && !desc->sunlit[0];
}

/** Give a cascade its receiver mask: the rows of its light space x and y and the first word of
 * the mask.
 *
 * @param desc The cascade
 * @param m World space to the light space of the cascade
 * @param receivers Index of the masks of the view
 * @param cascade The cascade
 */
static void box_gpu_cull_receiver_axes(
    box_gpu_cull_desc_t *desc,
    mat4 m,
    int32_t receivers,
    int32_t cascade)
{
    int32_t k, j;
    for (k = 0; k < 2; k ++) {
        for (j = 0; j < 4; j ++) {
            desc->frustum.axes[k][j] = m[j][k];
        }
    }

    desc->frustum.flags[2] = 1u + (uint32_t)(receivers * BOX_GPU_RECEIVER_VIEW_WORDS +
        cascade * BOX_GPU_RECEIVER_WORDS);
}

/** Add the receiver masks of a view whose cascades cull their dynamic casters by the surfaces it
 * draws: a lit view with cascades that draw dynamic casters, that culls by occlusion and draws a
 * depth prepass, with no planar reflection or fog volume, whose surfaces its depths hold.
 *
 * The static casters a cascade keeps in its cache are never culled by the masks, as the surfaces
 * of later frames may receive them.
 *
 * Its late phase culls the dynamic casters of the cascades against the masks.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param v The view
 * @param view The frustum of the view
 * @param hiz Pyramid of the view, NULL for a view that does not cull by occlusion
 * @param slot Slot of the view in the view buffer
 * @param lens The lens of the view
 * @param u Uniforms of the view, with its cascades
 * @return Index of the masks of the view, -1 for a view without
 */
static int32_t box_gpu_cull_receivers(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    const box_gpu_cull_desc_t *view,
    const box_gpu_hiz_t *hiz,
    int32_t slot,
    const box_gpu_lens_t *lens,
    const box_gpu_view_uniforms_t *u)
{
    int32_t result = -1, i;
    bool prepass = false, dynamic = false;
    mat4 inv;
    for (i = 0; i < (int32_t)u->shadow_config[0] && !dynamic; i ++) {
        const box_gpu_cascade_plan_t *plan = box_gpu_shadow_plan(gpu, slot, i);
        dynamic = plan && plan->dynamic;
    }

    if (!dynamic || !v->shadows.enabled || !v->cull.enabled ||
        !v->cull.receivers || !v->lights.enabled || !hiz || hiz->freeze ||
        !(v->features & BOX_RENDER_FEATURE_DEPTH_PREPASS) ||
        v->debug.wireframe == WireframeOnly ||
        !box_camera_has_depth(&v->camera_data) || v->planar_count > 0 ||
        (v->fog_count > 0 && v->light_settings.fog_volumes))
    {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&packet->batches) && !prepass; i ++) {
        const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t, i);
        prepass = box_gpu_prepass_draws(b) && box_gpu_cull_wants(gpu, b, v->scene, view);
    }

    if (!prepass) {
        goto done;
    }

    glm_mat4_inv(ECS_CONST_CAST(vec4*, lens->view_proj), inv);
    result = box_gpu_receivers_add(gpu, v, slot, inv, u, packet->diffuse_thickness);
done:
    return result;
}

/** Add the frustums of a cascade of a view: the static casters of each rectangle it renders into
 * its cache, sparse but when it renders them whole, and the dynamic casters it draws over the
 * cache, culled by the receiver masks of the view when it has them.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param v The view
 * @param slot Slot of the view in the view buffer
 * @param index Index of the view in the packet
 * @param cascade The cascade
 * @param receivers Index of the receiver masks of the view, -1 for none
 * @param u Uniforms of the view, with the matrix of the cascade
 */
static void box_gpu_cull_cascade(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    int32_t slot,
    int32_t index,
    int32_t cascade,
    int32_t receivers,
    const box_gpu_view_uniforms_t *u)
{
    box_gpu_cull_t *c = gpu->cull;
    const box_gpu_cascade_plan_t *plan = box_gpu_shadow_plan(gpu, slot, cascade);
    uint32_t bounds = v->cull.bounds ? BOX_GPU_CULL_BOUNDS : 0;
    int32_t r, lit = v->sunlit_key ? v->sunlit_count : 0;
    for (r = 0; plan && r < plan->rects; r ++) {
        box_gpu_cull_desc_t *f = ecs_vec_append_t(NULL, &c->frustums, box_gpu_cull_desc_t);
        vec4 *m = ECS_CONST_CAST(vec4*, plan->frustum[r]);
        box_gpu_cull_desc_init(f, v->key, slot, BOX_GPU_CASCADE_STATIC(cascade, r), index,
            BOX_GPU_CULL_CASTERS | BOX_GPU_CULL_STATIC | (plan->whole ? 0 : BOX_GPU_CULL_SPARSE));
        box_gpu_cull_desc_sunlit(f, packet, v->sunlit_first, lit);
        f->apart = v->shadows.apart;
        f->lod = v->lod.levels > 1 ? plan->lod : plan->pixels;
        f->calm = plan->calm;
        f->ortho_height = plan->ortho_height;
        if (v->cull.enabled) {
            f->flags |= bounds;
            box_gpu_cull_desc_project(f, m, plan->pixels, v->shadows.min_texels, false);
        }
    }

    if (plan && plan->dynamic) {
        box_gpu_cull_desc_t *f = ecs_vec_append_t(NULL, &c->frustums, box_gpu_cull_desc_t);
        vec4 *m = ECS_CONST_CAST(vec4*, u->shadow_matrix[cascade]);
        box_gpu_cull_desc_init(f, v->key, slot, cascade, index, BOX_GPU_CULL_CASTERS |
            BOX_GPU_CULL_DYNAMIC | (receivers >= 0 ? BOX_GPU_CULL_DEFERRED : 0));
        box_gpu_cull_desc_sunlit(f, packet, v->sunlit_first, lit);
        f->apart = v->shadows.apart;
        f->lod = v->lod.levels > 1 ? 0.0f : plan->pixels;
        f->calm = plan->calm;
        f->ortho_height = plan->ortho_height;
        if (v->cull.enabled) {
            f->flags |= bounds;
            box_gpu_cull_desc_project(f, m, plan->pixels, v->shadows.min_texels, false);
            if (receivers >= 0) {
                box_gpu_cull_receiver_axes(f, m, receivers, cascade);
                box_gpu_shadow_mask(gpu, slot, cascade, f->frustum.flags[2]);
            }
        }
    }
}

void box_gpu_cull_add(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_packet_t *packet,
    int32_t index,
    int32_t slot,
    const box_gpu_lens_t *lens,
    const box_gpu_view_uniforms_t *u)
{
    box_gpu_cull_t *c = gpu->cull;
    const box_render_view_t *v = ecs_vec_get_t(&packet->views, box_render_view_t, index);
    box_gpu_cull_uniforms_t base;
    box_gpu_cull_desc_t view;
    box_gpu_cull_history_t *history = NULL;
    box_gpu_hiz_t *hiz = NULL;
    bool draws = box_camera_has_depth(&v->camera_data);
    int32_t i, cascades = draws ? (int32_t)u->shadow_config[0] : 0;
    int32_t copies = cascades ? gpu->options.cull_copies : 0;
    box_gpu_cull_base_init(gpu, &base);
    box_gpu_cull_desc_init(&view, v->key, slot, -1, index, draws ? 0 : BOX_GPU_CULL_EMPTY);
    view.report = !v->target && v->view && !v->outer;
    float pixels = fabsf(lens->proj[1][1]) * (float)t->desc.render_height * 0.5f;
    if (v->lod.levels < 2 && box_render_view_cull_camera(v)->ortho) {
        view.lod = pixels;
    }

    if (v->cull.enabled) {
        box_gpu_cull_desc_project(&view, ECS_CONST_CAST(vec4*, lens->view_proj),
            lens->proj[1][1] * (float)t->desc.render_height * 0.5f, v->cull.min_dimension,
            !box_render_view_cull_camera(v)->ortho);
        view.flags |= v->cull.bounds && draws ? BOX_GPU_CULL_BOUNDS : 0;
    }

    if (v->cull.enabled && v->portal_count > 0 &&
        v->portal_first + v->portal_count <= ecs_vec_count(&packet->portals))
    {
        view.portals = ecs_vec_get_t(&packet->portals, vec4, v->portal_first);
        view.portal_count = v->portal_count;
    }

    if (v->cull.enabled && v->cull.occlusion) {
        hiz = v->freeze.enabled
            ? box_gpu_hiz_frozen(gpu, v, packet->frame, t->desc.render_width,
                t->desc.render_height)
            : box_gpu_hiz_get(gpu, t->desc.render_width, t->desc.render_height);
    }

    if (hiz) {
        history = box_gpu_hiz_history(gpu, t, v);
        box_gpu_hiz_ranges(gpu, history, packet, index);
        base.hiz[0] = hiz->width;
        base.hiz[1] = hiz->height;
        base.hiz[2] = hiz->levels;
        view.flags |= BOX_GPU_CULL_HISTORY | (v->mark_count ? BOX_GPU_CULL_MARKED : 0);
    }

    int32_t receivers = cascades
        ? box_gpu_cull_receivers(gpu, packet, v, &view, hiz, slot, lens, u) : -1;
    ecs_vec_clear(&c->frustums);
    *ecs_vec_append_t(NULL, &c->frustums, box_gpu_cull_desc_t) = view;
    for (i = 0; i < cascades; i ++) {
        box_gpu_cull_cascade(gpu, packet, v, slot, index, i, receivers, u);
    }

    const box_gpu_cascade_plan_t *first = box_gpu_shadow_plan(gpu, slot, 0);
    for (i = 0; first && i < copies; i ++) {
        box_gpu_cull_desc_t *copy = ecs_vec_append_t(NULL, &c->frustums, box_gpu_cull_desc_t);
        box_gpu_cull_desc_init(copy, v->key, slot, cascades + i, index, BOX_GPU_CULL_CASTERS);
        box_gpu_cull_desc_sunlit(copy, packet, v->sunlit_first,
            v->sunlit_key ? v->sunlit_count : 0);
        copy->apart = v->shadows.apart;
        copy->lod = v->lod.levels > 1 ? 0.0f : first->pixels;
        if (v->cull.enabled) {
            copy->flags |= v->cull.bounds ? BOX_GPU_CULL_BOUNDS : 0;
            box_gpu_cull_desc_project(copy, ECS_CONST_CAST(vec4*, u->shadow_matrix[0]),
                first->pixels, v->shadows.min_texels, false);
        }
    }

    glm_mat4_copy(ECS_CONST_CAST(vec4*, lens->view_proj), base.view_proj);
    box_gpu_cull_lod_begin(c, v, lens->camera, &base);
    if (!c->lod_levels) {
        c->lod_levels = BOX_GPU_LOD_PROJECTED;
        base.projection[2] = pixels;
    }

    c->pooling = true;
    c->casters = receivers >= 0;
    box_gpu_cull_groups_add(gpu, packet, v->scene, ecs_vec_first(&c->frustums),
        ecs_vec_count(&c->frustums), &base, history, hiz);
    c->casters = false;
    c->pooling = false;
    box_gpu_cull_lod_end(c);
}

void box_gpu_cull_reflect_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    int32_t index,
    int32_t slot,
    mat4 view_proj,
    const float *camera,
    float pixels,
    const box_render_planar_t *rec)
{
    box_gpu_cull_t *c = gpu->cull;
    const box_render_view_t *v = ecs_vec_get_t(&packet->views, box_render_view_t, index);
    box_gpu_cull_uniforms_t base;
    box_gpu_cull_desc_t f;
    box_gpu_cull_base_init(gpu, &base);
    box_gpu_cull_desc_init(&f, v->key, slot, -1, index, BOX_GPU_CULL_REFLECT);
    box_gpu_cull_desc_place(&f, packet, &rec->place);
    if (v->cull.enabled) {
        box_gpu_cull_desc_project(&f, view_proj, pixels, v->cull.min_dimension, true);
        f.flags |= v->cull.bounds ? BOX_GPU_CULL_BOUNDS : 0;
    }

    c->exclude_page = rec->exclude_page;
    c->exclude_slot = rec->exclude_slot;
    box_gpu_cull_lod_begin(c, v, camera, &base);
    box_gpu_cull_groups_add(gpu, packet, v->scene, &f, 1, &base, NULL, NULL);
    box_gpu_cull_lod_end(c);
    c->exclude_page = 0;
    c->exclude_slot = 0;
}

/** Give the frustum of an octant of a point light tile its planes and, with a smallest size,
 * the texels per radian of the octahedral map of the tile.
 *
 * Its w is the sum of the distances to the light along the axes of the octant over the root
 * of 3, which is never farther than the distance to the light.
 *
 * @param desc The description
 * @param tile The tile
 * @param octant The octant
 * @param min_texels Smallest projected size in texels of a caster, 0 for none
 */
static void box_gpu_cull_octant_project(
    box_gpu_cull_desc_t *desc,
    const box_render_shadow_tile_t *tile,
    int32_t octant,
    float min_texels)
{
    int32_t i;
    box_render_shadow_octant_planes(tile, octant, desc->frustum.planes);
    if (min_texels <= 0) {
        goto done;
    }

    desc->frustum.clip_w[3] = 0.0f;
    for (i = 0; i < 3; i ++) {
        float axis = ((octant >> i) & 1 ? -1.0f : 1.0f) / sqrtf(3.0f);
        desc->frustum.clip_w[i] = axis;
        desc->frustum.clip_w[3] -= axis * tile->position[i];
    }

    desc->frustum.size[0] = (float)tile->size / sqrtf(4.0f * GLM_PIf);
    desc->frustum.size[1] = min_texels;
    desc->frustum.size[2] = 1.0f;
    desc->flags |= BOX_GPU_CULL_SIZE;
done:
    return;
}

void box_gpu_cull_casters_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    ecs_entity_t scene,
    int32_t slot,
    const box_render_shadow_tile_t *tiles,
    const bool *renders,
    int32_t count,
    float min_texels)
{
    box_gpu_cull_t *c = gpu->cull;
    box_gpu_cull_uniforms_t base;
    uint32_t bounds = box_gpu_cull_scene_bounds(packet, scene) ? BOX_GPU_CULL_BOUNDS : 0;
    int32_t i, o;
    box_gpu_cull_base_init(gpu, &base);
    ecs_vec_clear(&c->frustums);
    for (i = 0; i < count; i ++) {
        bool octahedral = tiles[i].projection == BOX_RENDER_SHADOW_OCTAHEDRAL;
        if (renders && !renders[i]) {
            continue;
        }

        for (o = 0; o < (octahedral ? BOX_RENDER_SHADOW_OCTANTS : 1); o ++) {
            box_gpu_cull_desc_t *f = ecs_vec_append_t(NULL, &c->frustums, box_gpu_cull_desc_t);
            box_gpu_cull_desc_init(f, 0, slot, BOX_GPU_ATLAS_FRUSTUM(i, o), -1,
                BOX_GPU_CULL_CASTERS | bounds);
            if (octahedral) {
                box_gpu_cull_octant_project(f, &tiles[i], o, min_texels);
            } else if (min_texels > 0) {
                vec4 *m = ECS_CONST_CAST(vec4*, tiles[i].matrix);
                box_gpu_cull_desc_project(f, m, 0.5f * (float)tiles[i].size *
                    glm_vec3_norm((vec3){m[0][1], m[1][1], m[2][1]}), min_texels, true);
            } else {
                box_gpu_cull_planes(ECS_CONST_CAST(vec4*, tiles[i].matrix), f->frustum.planes);
            }

            glm_vec3_copy(ECS_CONST_CAST(float*, tiles[i].position), f->frustum.light);
            f->frustum.light[3] = 1.0f;
            box_gpu_cull_desc_sunlit(f, packet, tiles[i].lit_first, tiles[i].lit_count);
        }
    }

    if (ecs_vec_count(&c->frustums)) {
        box_gpu_cull_groups_add(gpu, packet, scene, ecs_vec_first(&c->frustums),
            ecs_vec_count(&c->frustums), &base, NULL, NULL);
    }
}

bool box_gpu_cull_capture_draws(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    ecs_entity_t scene,
    int32_t cascade)
{
    bool result = b->scene == scene && b->bake && b->view == -1 && b->blend == Opaque &&
        box_render_is_mesh(b->pipeline) && b->instance_count &&
        (cascade < 0 || b->shadow);
    if (result) {
        const box_gpu_batch_t *r = box_gpu_batch_resolved(gpu, b);
        result = r && r->ready;
    }

    return result;
}

bool box_gpu_cull_carried_draws(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    ecs_entity_t scene,
    int32_t sector)
{
    bool result = b->scene == scene && b->carried && b->view == -1 && b->blend == Opaque &&
        box_render_is_mesh(b->pipeline) && b->instance_count && (sector < 0 ||
        box_sector_owner_admits(b->sector, sector) || box_sector_owner_admits(b->sector, 0));
    if (result) {
        const box_gpu_batch_t *r = box_gpu_batch_resolved(gpu, b);
        result = r && r->ready;
    }

    return result;
}

void box_gpu_cull_capture_cascade_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    ecs_entity_t scene,
    const box_render_place_t *place,
    mat4 view_proj)
{
    box_gpu_cull_uniforms_t base;
    box_gpu_cull_desc_t f;
    box_gpu_cull_base_init(gpu, &base);
    box_gpu_cull_desc_init(&f, 0, 0, 0, -1, BOX_GPU_CULL_BAKE | BOX_GPU_CULL_CASTERS |
        (box_gpu_cull_scene_bounds(packet, scene) ? BOX_GPU_CULL_BOUNDS : 0));
    box_gpu_cull_desc_place(&f, packet, place);
    box_gpu_cull_desc_project(&f, view_proj, 0, 0, true);
    box_gpu_cull_groups_add(gpu, packet, scene, &f, 1, &base, NULL, NULL);
}

#endif
