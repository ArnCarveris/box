/**
 * @file render/portal_lights.c
 * @brief Lighting of portal-room scenes in the light extract: the sector of every light, light
 * culling by what the views see through portals, and the shading block of every view.
 *
 * The traversal here is the views' own, independent of whether they cull by portals: a view
 * with CullSettings.portals off still lights and fogs its sectors.
 */

#include "portal_lights.h"
#include "portal_marks.h"

box_render_portal_lights_t* box_render_portal_lights_new(void)
{
    box_render_portal_lights_t *result = ecs_os_calloc_t(box_render_portal_lights_t);

    ecs_vec_init_t(NULL, &result->views, box_render_portal_view_t, 0);
    ecs_vec_init_t(NULL, &result->apertures, box_portal_aperture_t, 0);
    ecs_vec_init_t(NULL, &result->lights, box_portal_light_t, 0);

    return result;
}

void box_render_portal_lights_free(
    box_render_portal_lights_t *s)
{
    int32_t i;

    if (s) {
        for (i = 0; i < ecs_vec_size(&s->views); i ++) {
            box_render_portal_view_t *v = &ecs_vec_first_t(
                &s->views, box_render_portal_view_t)[i];
            box_portal_vis_fini(&v->vis);
            ecs_os_free(v->seen);
        }

        ecs_vec_fini_t(NULL, &s->views, box_render_portal_view_t);
        ecs_vec_fini_t(NULL, &s->apertures, box_portal_aperture_t);
        ecs_vec_fini_t(NULL, &s->lights, box_portal_light_t);
        ecs_os_free(s);
    }
}

/** Get the world position of a point relative to the render origin of the packet.
 *
 * @param s The state
 * @param relative The point
 * @param out Receives the world position
 */
static void box_render_portal_lights_world(
    const box_render_portal_lights_t *s,
    const float *relative,
    vec3 out)
{
    int32_t i;
    for (i = 0; i < 3; i ++) {
        out[i] = (float)(s->origin[i] + (double)relative[i]);
    }
}

/** Make room for the views of a frame, keeping the traversal results of earlier frames.
 *
 * @param s The state
 * @param count Views of the frame
 */
static void box_render_portal_lights_reserve(
    box_render_portal_lights_t *s,
    int32_t count)
{
    int32_t i, size = ecs_vec_size(&s->views);

    if (count > size) {
        ecs_vec_set_size_t(NULL, &s->views, box_render_portal_view_t, count);
        for (i = size; i < ecs_vec_size(&s->views); i ++) {
            box_render_portal_view_t *v = &ecs_vec_first_t(
                &s->views, box_render_portal_view_t)[i];
            ecs_os_memset_t(v, 0, box_render_portal_view_t);
            box_portal_vis_init(&v->vis);
        }
    }

    ecs_vec_set_count_t(NULL, &s->views, box_render_portal_view_t, count);
}

/** Walk the sectors a view through a warp sees, from the traversal of the view it is seen in.
 *
 * @param s The state, whose earlier views are walked
 * @param v The view of the packet
 * @param out Receives what it sees
 * @return Whether the outer view sees the warp and its traversal saw every sector it reaches
 */
static bool box_render_portal_lights_through(
    const box_render_portal_lights_t *s,
    const box_render_view_t *v,
    box_render_portal_view_t *out)
{
    const box_render_portal_view_t *outer = ecs_vec_get_t(&s->views, box_render_portal_view_t,
        v->outer - 1);
    int32_t i, count = outer->walked ? ecs_vec_count(&outer->vis.warps) : 0;
    bool result = false;

    for (i = 0; i < count && !result; i ++) {
        const box_portal_entry_t *warp = ecs_vec_get_t(&outer->vis.warps, box_portal_entry_t, i);

        result = warp->via == v->warp && box_portal_traverse_warp(s->index, v->scene,
            &outer->camera, warp, &out->camera, &out->vis);
    }

    return result;
}

/** Walk the sectors one view sees: a frozen view sees what its kept traversal saw, so the lights
 * of the sectors it did not see stay off as their instances do.
 *
 * @param world The world
 * @param s The state
 * @param v The view of the packet
 * @param out Receives what it sees
 */
static void box_render_portal_lights_walk(
    ecs_world_t *world,
    const box_render_portal_lights_t *s,
    const box_render_view_t *v,
    box_render_portal_view_t *out)
{
    const Camera *c = &v->camera_data;
    const View *view = v->view && ecs_is_alive(world, v->view)
        ? ecs_get(world, v->view, View)
        : NULL;
    int32_t count = ecs_vec_count(&s->index->sector->sectors), i;
    const box_portal_frozen_t *kept = NULL;
    mat4 proj, view_matrix, view_proj;
    vec3 eye;

    out->scene = v->scene;
    out->walked = view && !c->ortho && box_sector_index_has(s->index->sector, v->scene);
    if (!out->walked) {
        goto done;
    }

    kept = view->culling.freeze_portals ? box_portal_frozen(s->index, v->view) : NULL;

    if (v->outer) {
        out->walked = box_render_portal_lights_through(s, v, out);
        if (!out->walked) {
            goto done;
        }
    } else if (kept) {
        out->camera = kept->camera;
        box_portal_vis_copy(&out->vis, &kept->vis);
    } else {
        box_camera_projection(c, glm_max(BOX_RENDER_PORTAL_LIGHTS_ASPECT, c->aspect_ratio),
            1.0f, proj);
        glm_mat4_copy(ECS_CONST_CAST(vec4*, v->view_matrix), view_matrix);
        glm_translate(view_matrix, (vec3){ (float)-s->origin[0], (float)-s->origin[1],
            (float)-s->origin[2] });
        glm_mat4_mul(proj, view_matrix, view_proj);
        box_render_portal_lights_world(s, v->camera_transform[3], eye);
        box_portal_camera_init(&out->camera, view_proj, eye);
        box_portal_camera_sector(world, s->index, v->camera, &out->camera);
        out->camera.warps = box_portal_warp_direct() ? BOX_PORTAL_WARPS_MAX : 0;
        box_portal_traverse(s->index, v->scene, &out->camera, &out->vis);
    }

    out->walked = !out->vis.truncated;

    if (out->seen_count < count) {
        ecs_os_free(out->seen);
        out->seen = ecs_os_malloc_n(bool, count);
        out->seen_count = count;
    }

    ecs_os_memset(out->seen, 0, count * ECS_SIZEOF(bool));
    for (i = 0; i < ecs_vec_count(&out->vis.entries); i ++) {
        const box_portal_entry_t *e = ecs_vec_get_t(&out->vis.entries, box_portal_entry_t, i);
        if (!e->sky_only) {
            out->seen[e->sector] = true;
        }
    }
done:
    return;
}

void box_render_portal_lights_begin(
    ecs_world_t *world,
    box_render_portal_lights_t *s,
    const box_render_packet_t *p)
{
    int32_t i, count = ecs_vec_count(&p->views);

    box_dvec3_copy(p->origin, s->origin);
    s->index = box_portal_index(world);
    if (s->index && ecs_vec_count(&s->index->sector->sectors) < 2) {
        s->index = NULL;
    }

    box_render_portal_lights_reserve(s, s->index ? count : 0);
    if (!s->index) {
        goto done;
    }

    box_portal_apertures(world, s->index, &s->apertures);
    for (i = 0; i < count; i ++) {
        box_render_portal_lights_walk(world, s,
            ecs_vec_get_t(&p->views, box_render_view_t, i),
            ecs_vec_get_t(&s->views, box_render_portal_view_t, i));
    }
done:
    return;
}

bool box_render_portal_lights_seen(
    const box_render_portal_lights_t *s,
    int32_t view,
    ecs_entity_t scene,
    const float *center,
    float range,
    ecs_entity_t owner)
{
    const box_render_portal_view_t *v = s->index && view >= 0 &&
        view < ecs_vec_count(&s->views)
            ? ecs_vec_get_t(&s->views, box_render_portal_view_t, view)
            : NULL;
    bool result = !v || !v->walked || v->scene != scene;
    uint32_t code = result ? 0 : box_sector_owner_code(s->index->sector, owner);

    if (!result) {
        box_portal_light_t light = {
            .range = range,
            .sector = 0
        };

        box_render_portal_lights_world(s, center, light.position);
        if (code != BOX_SECTOR_OWNER_OUTDOORS) {
            result = box_portal_light_owner_reaches(s->index, &s->apertures, &light, code,
                v->seen);
        } else {
            result = box_portal_light_reaches(s->index, &s->apertures, &light, v->seen);
        }
    }

    return result;
}

void box_render_portal_lights_tag(
    const ecs_world_t *world,
    const box_render_portal_lights_t *s,
    ecs_entity_t scene,
    ecs_vec_t *lights,
    const ecs_vec_t *entities)
{
    int32_t i, count = ecs_vec_count(lights);
    bool sectors = s->index && box_sector_index_has(s->index->sector, scene);

    for (i = 0; i < count; i ++) {
        box_render_light_t *l = ecs_vec_get_t(lights, box_render_light_t, i);
        l->sector = 0;
        if (sectors && l->range > 0) {
            ecs_entity_t e = *ecs_vec_get_t(entities, ecs_entity_t, i);
            vec3 at;
            box_render_portal_lights_world(s, l->position, at);
            int32_t sector = box_portal_sector_owned(world, s->index, e, at);

            if (sector < 0) {
                sector = box_portal_light_sector(s->index, scene, at);
            }

            l->sector = (uint32_t)sector + 1u;
        }
    }
}

void box_render_portal_lights_lit(
    box_render_portal_lights_t *s,
    ecs_entity_t scene,
    const box_render_light_t *light,
    box_render_packet_t *p,
    box_render_shadow_tile_t *tile)
{
    int32_t sectors = s->index ? ecs_vec_count(&s->index->sector->sectors) : 0;
    box_portal_light_t from = {
        .range = light->range,
        .sector = (int32_t)light->sector - 1
    };

    tile->lit_first = 0;
    tile->lit_count = 0;

    if (!sectors || !light->sector || !box_sector_index_has(s->index->sector, scene)) {
        goto done;
    }

    box_render_portal_lights_world(s, light->position, from.position);
    tile->lit_first = ecs_vec_count(&p->sunlit);
    tile->lit_count = sectors;
    box_portal_light_lit(s->index, &s->apertures, &from,
        ecs_vec_grow_t(NULL, &p->sunlit, bool, sectors));

done:
    return;
}

/** Fill the scratch lights with the lights of a view as the portals see them.
 *
 * @param s The state
 * @param lights box_render_light_t, the lights of the view, NULL for none
 */
static void box_render_portal_lights_fill(
    box_render_portal_lights_t *s,
    const ecs_vec_t *lights)
{
    int32_t i, count = lights ? ecs_vec_count(lights) : 0;

    ecs_vec_set_count_t(NULL, &s->lights, box_portal_light_t, count);
    for (i = 0; i < count; i ++) {
        const box_render_light_t *l = ecs_vec_get_t(lights, box_render_light_t, i);
        box_portal_light_t *out = ecs_vec_get_t(&s->lights, box_portal_light_t, i);

        box_render_portal_lights_world(s, l->position, out->position);
        out->range = l->range;
        out->intensity = glm_max(l->color[0], glm_max(l->color[1], l->color[2]));
        out->sector = l->sector ? (int32_t)l->sector - 1 : -1;
    }
}

/** Get the key of the sectors whose casters the sun cascades of a view render: 0 for every sector,
 * when the view may see the outdoors and the index has no apart sector, else a hash of its sunlit
 * flags.
 *
 * An apart sector (Sector.apart) shares its position with others, so what it owns casts in no
 * cascade: its flag is cleared, and a view that may see the outdoors flags every other. Only the
 * cascades of a view in one that has its own sun render its casters, and no others.
 *
 * @param v The view
 * @param index The sector index
 * @param sunlit Per sector of the portal index whether the sun lights it
 * @param count Sectors
 * @param own Apart sector whose own sun lights the view, 0 or below for none
 * @return The key
 */
static uint32_t box_render_portal_sunlit_key(
    const box_render_view_t *v,
    const box_sector_index_t *index,
    bool *sunlit,
    int32_t count,
    int32_t own)
{
    const box_sector_t *sectors = ecs_vec_first_t(&index->sectors, box_sector_t);
    bool outdoors = box_render_portal_outdoors(v), apart = false;
    uint32_t result = 0;
    int32_t i;

    for (i = 0; i < count; i ++) {
        apart |= sectors[i].apart;
    }

    if (!outdoors || apart) {
        result = 2166136261u;
        for (i = 0; i < count; i ++) {
            sunlit[i] = own > 0 ? i == own : !sectors[i].apart && (outdoors || sunlit[i]);
            result = (result ^ (sunlit[i] ? 1u : 0u)) * 16777619u;
        }

        result |= 1u;
    }

    return result;
}

void box_render_portal_lights_view(
    ecs_world_t *world,
    box_render_portal_lights_t *s,
    box_render_packet_t *p,
    int32_t view,
    const ecs_vec_t *lights,
    const float *sun)
{
    box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, view);
    const box_render_portal_view_t *pv = s->index && view < ecs_vec_count(&s->views)
        ? ecs_vec_get_t(&s->views, box_render_portal_view_t, view)
        : NULL;

    v->sector_first = ecs_vec_count(&p->sectors);
    v->sector_count = 0;
    v->sunlit_first = ecs_vec_count(&p->sunlit);
    v->sunlit_count = 0;
    v->sunlit_key = 0;
    if (pv && !v->camera_data.ortho && box_sector_index_has(s->index->sector, v->scene)) {
        int32_t sectors = ecs_vec_count(&s->index->sector->sectors);
        int32_t own = v->lights.apart ? box_sector_index_of(s->index->sector, v->place) : 0;
        bool *sunlit = ecs_vec_grow_t(NULL, &p->sunlit, bool, sectors);
        box_portal_shade_desc_t desc;
        vec3 eye;

        box_render_portal_lights_world(s, v->camera_transform[3], eye);
        ecs_os_memset_n(sunlit, 0, bool, sectors);
        sunlit[0] = true;

        box_render_portal_lights_fill(s, lights);
        desc = (box_portal_shade_desc_t){
            .index = s->index,
            .scene = v->scene,
            .vis = pv->walked ? &pv->vis : NULL,
            .apertures = &s->apertures,
            .lights = ecs_vec_first_t(&s->lights, box_portal_light_t),
            .light_count = ecs_vec_count(&s->lights),
            .sun = sun,
            .own = own,
            .eye = eye,
            .sunlit = sunlit
        };

        if (box_portal_shade_pack(world, &desc, &p->sectors, BOX_PORTAL_SHADE_MAX)) {
            v->sector_count = ecs_vec_count(&p->sectors) - v->sector_first;
            v->sunlit_count = sectors;
            v->sunlit_key = box_render_portal_sunlit_key(v, s->index->sector, sunlit, sectors,
                own);
        } else {
            ecs_vec_set_count_t(NULL, &p->sunlit, bool, v->sunlit_first);
        }
    }
}
